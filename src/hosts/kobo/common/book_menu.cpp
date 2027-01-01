#include "app/reader/panels/choice.h"
#include "book_menu.h"
#include "native_symbol.h"
#include "book_access.h"
#include "local_book_path.h"
#include "publication/local_resources.h"
#include "support/strings.h"
#include "support/diagnostics.h"
#include <QAction>
#include <QCoreApplication>
#include <QLabel>
#include <QWidgetAction>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QHash>
#include <QApplication>
#include <QEvent>
#include <QInputEvent>
#include <memory>
#include <QMenu>
#include <QPointer>
#include <QVariantMap>
#include <dlfcn.h>

namespace kobalt {
namespace {
QString bookIdentity(const void *volume)
{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    static const auto get = symbol<QString (*)(const void *)>("_ZNK7Content5getIdEv");
    return get ? get(volume) : QString();
#else
    static const auto get =
            symbol<QString (*)(const void *, const QString &)>("_ZNK7Content5getIdERK7QString");
    return get ? get(volume, QString()) : QString();
#endif
}

struct NativeBook
{
    QString path;
    qint64 size;
    QDateTime modified;
    ReaderBookRoute route;

    bool matches(const QFileInfo &file) const
    {
        return path == file.filePath() && size == file.size() && modified == file.lastModified();
    }
};

// Process-local only. A file replacement invalidates its remembered route.
QHash<QString, NativeBook> nativeBooks;

struct MenuCallbacks
{
    OpeningTap tap;
    std::function<bool()> ready, defaultReader;
    const BookProviders *providers = &BookProviders::builtIn();
};

MenuCallbacks &menuCallbacks()
{
    // NickelHook can initialize the reader before this file's global constructors.
    // Construct these callbacks on first use so later initialization cannot erase them.
    static MenuCallbacks callbacks;
    return callbacks;
}

void addReaderChoice(void *controller, const void *volume, QMenu *menu);

struct OpeningChoice
{
    QString identity;
    bool kobalt;
    LibraryOpening opening{};
};

std::unique_ptr<OpeningChoice> pendingChoice;

// A new user action abandons any opening that never reached Nickel's reader
// handoff. The release which selected the action has already been delivered.
class ChoiceLifetime final : public QObject
{
    static void abandonChoice()
    {
        // A modal confirmation can be part of Nickel's authorization.
        if (pendingChoice && pendingChoice->opening.reader == RecentReader::Nickel
            && QApplication::activeModalWidget())
            return;
        pendingChoice.reset();
    }

    bool eventFilter(QObject *, QEvent *event) override
    {
        switch (event->type()) {
        case QEvent::TouchBegin:
        case QEvent::MouseButtonPress: {
            // Qt delivers one press to the window and then to the widget.
            // Home can already paint the highlight between those deliveries.
            const auto stamp = static_cast<QInputEvent *>(event)->timestamp();
            auto &tap = menuCallbacks().tap;
            if (!stamp || stamp != lastStamp || !tap.press.isValid()) {
                tap.press.start();
                tap.release.invalidate();
            }
            lastStamp = stamp;
            abandonChoice();
            break;
        }
        case QEvent::TouchEnd:
        case QEvent::MouseButtonRelease: {
            auto &tap = menuCallbacks().tap;
            if (tap.press.isValid() && !tap.release.isValid())
                tap.release.start();
            break;
        }
        case QEvent::TouchCancel:
            menuCallbacks().tap = {};
            break;
        case QEvent::KeyPress:
            menuCallbacks().tap = {};
            abandonChoice();
            break;
        default:
            break;
        }
        return false;
    }

    unsigned long lastStamp = 0;

public:
    explicit ChoiceLifetime(QObject *parent) : QObject(parent) { }
};
} // namespace

const BookProviders &bookProviders()
{
    return *menuCallbacks().providers;
}

bool previewBook(const void *volume)
{
    static const auto preview = symbol<bool (*)(const void *)>("_ZNK6Volume9isPreviewEv");
    if (!volume)
        return false;
    if (preview)
        return preview(volume);
    // Both supported firmware families store preview accessibility as 6.
    static const auto values = symbol<QVariantMap (*)(const void *)>("_ZNK6Volume11getDbValuesEv");
    return values && values(volume).value("Accessibility").toInt() == 6;
}

bool isKoboCloudBook(const void *volume)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    static const auto isCloud = symbol<bool (*)(const void *)>("_ZNK6Volume11isKoboCloudEv");
    return volume && isCloud && isCloud(volume);
#else
    Q_UNUSED(volume);
    return false;
#endif
}

RememberedBooks rememberedBooks()
{
    return [books = nativeBooks](const QString &id, const QFileInfo &file) {
        const auto book = books.constFind(id);
        return book != books.constEnd() && book->matches(file);
    };
}

void rememberNativeBook(const QString &identity, const QString &path, bool protectedBook)
{
    const QFileInfo file(path);
    if (identity.isEmpty() || path.isEmpty() || !file.isFile())
        return;
    nativeBooks.insert(
            identity,
            { path, file.size(), file.lastModified(),
              protectedBook ? ReaderBookRoute::Protected : ReaderBookRoute::Remembered });
}

// Nickel indexes local documents by MIME type. Keep a mismatched suffix or
// a remote identity out of the extension-only document providers.
static QString localDocument(const QString &id, const QString &mime)
{
    if (mime == "application/epub+zip" && !id.endsWith(".txt.epub", Qt::CaseInsensitive))
        return {};
    auto path = localReaderBookPath(id);
    if (path.isEmpty())
        return {};
    if (mime == "application/epub+zip") {
        path.chop(5);
        return path;
    }
    const auto *provider = BookProviders::builtIn().resolve({ path });
    if (!provider || provider->input != BookProvider::Input::Document)
        return {};
    if (provider->id == "fb2"
        && (mime == "application/x-kobo-fb2" || mime == "application/x-fictionbook+xml"))
        return path;
    if (provider->id == "txt" && mime == "text/plain")
        return path;
    if (provider->id == "markdown"
        && (mime == "text/plain" || mime == "text/markdown" || mime == "text/x-markdown"))
        return path;
    return {};
}

bool readerBookFormatSupported(const void *volume)
{
    if (!volume || previewBook(volume))
        return false;
    static const auto values = symbol<QVariantMap (*)(const void *)>("_ZNK6Volume11getDbValuesEv");
    if (!values)
        return false;
    const auto mime = values(volume).value("MimeType").toString();
    const auto id = bookIdentity(volume);
    if (!localDocument(id, mime).isEmpty())
        return true;
    return !mime.isEmpty() && !id.endsWith(QLatin1String(".txt.epub"), Qt::CaseInsensitive)
            && menuCallbacks().providers->resolve({ id, id, mime });
}

static ReaderBookRoute bookRoute(const void *volume, QString *identity, QString *path,
                                 bool inspectPublication, const BookProvider **provider,
                                 BookInspection *inspection, bool *missingNative = nullptr)
{
    if (provider)
        *provider = nullptr;
    using Route = ReaderBookRoute;
    if (!readerBookFormatSupported(volume))
        return Route::Unsupported;
    static const auto values = symbol<QVariantMap (*)(const void *)>("_ZNK6Volume11getDbValuesEv");
    const auto fields = values(volume);
    const auto id = bookIdentity(volume);
    if (identity)
        *identity = id;
    if (!fields.value("AdobeLocation").toString().isEmpty())
        return Route::Protected;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    static const auto adobe = symbol<bool (*)(const void *)>("_ZNK7Content10isAdobeDrmEv");
    static const auto lcp = symbol<bool (*)(const void *)>("_ZNK7Content9isLcpEpubEv");
    if (!adobe || !lcp)
        return Route::Unsupported;
    if (adobe(volume) || lcp(volume))
        return Route::Protected;
#endif
    auto filename = localReaderBookPath(id);
    if (filename.isEmpty()) {
        filename = downloadedReaderBookPath(id);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        if (isKoboCloudBook(volume)) {
            static const auto nativePath = symbol<QString (*)(const void *)>(
                    "_ZN13VolumeManager17getVolumeFilePathERK6Volume");
            filename = nativePath ? nativePath(volume) : QString();
        }
#endif
    }
    if (filename.isEmpty() || !QFileInfo(filename).isFile()) {
        return Route::Unsupported;
    }
    if (path)
        *path = filename;
    BookRequest request{ filename, id, fields.value("MimeType").toString() };
    const auto route = nickel::classifyBookAccess(id, request.access);
    if (route != Route::Direct)
        return route;
    const auto document = localDocument(id, request.mediaType);
    if (!document.isEmpty()) {
        if (request.access != BookAccess::Local)
            return Route::Protected;
        const QFileInfo source(document);
        if (!source.isFile() || !source.isReadable() || source.isSymLink())
            return Route::Unsupported;
        // A converted TXT has two identities. Check the original as well as
        // the catalogue entry, and never open the generated EPUB as text.
        if (document != filename) {
            BookAccess access;
            const auto original = nickel::classifyBookAccess("file://" + document, access);
            if (original != Route::Direct || access != BookAccess::Local)
                return Route::Unsupported;
        }
        if (path)
            *path = document;
        if (provider)
            *provider = BookProviders::builtIn().resolve({ document });
        return Route::Direct;
    }
    const auto *selected = menuCallbacks().providers->resolve(request);
    if (!selected) {
        if (missingNative)
            *missingNative = request.access == BookAccess::Native;
        return request.access == BookAccess::Native ? Route::Protected : Route::Unsupported;
    }
    const QFileInfo fileInfo(filename);
    const auto cached = nativeBooks.constFind(id);
    if (cached != nativeBooks.constEnd()) {
        if (cached->matches(fileInfo))
            return cached->route;
        nativeBooks.remove(id);
    }
    if (!inspectPublication)
        return Route::Direct;
    // A local document is validated by its provider at open. Archive
    // providers still require the complete EPUB inspection below.
    if (selected->input == BookProvider::Input::Document && request.access == BookAccess::Local) {
        if (provider)
            *provider = selected;
        return Route::Direct;
    }
    QFile file(filename);
    BookInspection checked;
    QString error;
    if (!file.open(QIODevice::ReadOnly))
        return Route::Failed;
    const bool accepted =
            inspection ? checked.inspect(file, &error) : checked.publication.inspect(file, &error);
    if (!accepted) {
        diagnostic("native-resource-failed",
                   { { "stage", "publication-inspection" },
                     { "error_code", diagnosticErrorCode(error) } },
                   kobalt::DiagnosticSeverity::Error);
        if (checked.publication.protectedBook()) {
            rememberNativeBook(id, filename, true);
            return Route::Protected;
        }
        return Route::Failed;
    }
    if (inspection)
        *inspection = std::move(checked);
    if (provider)
        *provider = selected;
    return Route::Direct;
}

ReaderBookRoute readerBookRoute(const void *volume, QString *identity, QString *path,
                                const BookProvider **provider, BookInspection *inspection)
{
    return bookRoute(volume, identity, path, true, provider, inspection);
}

ReaderBookRoute readerBookCandidateRoute(const void *volume, QString *identity, QString *path)
{
    return bookRoute(volume, identity, path, false, nullptr, nullptr);
}

bool matchesRecentBook(const void *volume, const QString &identity, RecentReader reader)
{
    QString found;
    bool missingNative = false;
    const auto route = bookRoute(volume, &found, nullptr, false, nullptr, nullptr, &missingNative);
    return found == identity
            && (reader == RecentReader::Nickel ? missingNative : route == ReaderBookRoute::Direct);
}

void configureBookMenu(std::function<bool()> available, std::function<bool()> preferred,
                       const BookProviders &providers)
{
    auto &callbacks = menuCallbacks();
    callbacks.providers = &providers;
    callbacks.ready = std::move(available);
    callbacks.defaultReader = std::move(preferred);
    static auto *lifetime = new ChoiceLifetime(qApp);
    qApp->installEventFilter(lifetime);
}

void chooseReaderForOpening(const QString &identity, LibraryOpening opening)
{
    pendingChoice = std::make_unique<OpeningChoice>(
            OpeningChoice{ identity, opening.reader == RecentReader::Kobalt, opening });
}

OpeningTap takeOpeningTap()
{
    auto tap = menuCallbacks().tap;
    menuCallbacks().tap = {};
    // A held press can be too old for highlight feedback while its release is fresh.
    if (tap.press.isValid() && tap.press.hasExpired(1000))
        tap.press.invalidate();
    if (tap.release.isValid() && tap.release.hasExpired(1000))
        tap.release.invalidate();
    return tap;
}

bool readerChoice(const void *volume, bool preferred, LibraryOpening *opening)
{
    auto choice = std::move(pendingChoice);
    const auto tap = takeOpeningTap();
    const bool matches = choice && choice->identity == bookIdentity(volume);
    if (opening) {
        *opening = matches ? choice->opening : LibraryOpening{};
        // A later automatic open must not inherit an old gesture.
        if (!opening->tap.press.isValid() && !opening->tap.release.isValid())
            opening->tap = tap;
    }
    if (!matches)
        return preferred;
    diagnostic("reader-choice-consumed", { { "kobalt", choice->kobalt } });
    return choice->kobalt;
}
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
void (*nativeBookMenu)(void *, void *, const void *, QMenu *, const QString &, const QString &,
                       const void *);

extern "C" __attribute__((visibility("default"))) void
kobalt_book_menu(void *self, void *controller, const void *volume, QMenu *menu, const QString &page,
                 const QString &location, const void *tab)
{
    nativeBookMenu(self, controller, volume, menu, page, location, tab);
    addReaderChoice(controller, volume, menu);
}
#else
void (*nativeBookMenu)(void *, void *, const void *, QMenu *, const QString &, const QString &,
                       bool, const void *);

extern "C" __attribute__((visibility("default"))) void
kobalt_book_menu(void *self, void *controller, const void *volume, QMenu *menu, const QString &page,
                 const QString &location, bool flag, const void *tab)
{
    nativeBookMenu(self, controller, volume, menu, page, location, flag, tab);
    addReaderChoice(controller, volume, menu);
}
#endif
namespace {
void addReaderChoice(void *controller, const void *volume, QMenu *menu)
{
    const auto &callbacks = menuCallbacks();
    if (!menu || !callbacks.ready || !callbacks.ready() || !callbacks.defaultReader
        || !nativeBookMenu)
        return;
    const bool useKobalt = !callbacks.defaultReader();
    QString identity;
    // Only a Kobalt choice needs proof that Kobalt can read the publication.
    // Nickel must remain available for protected books and remembered fallbacks.
    const auto route = useKobalt ? readerBookRoute(volume, &identity)
                                 : readerBookCandidateRoute(volume, &identity);
    if (identity.isEmpty()
        || (useKobalt ? route != ReaderBookRoute::Direct : route == ReaderBookRoute::Unsupported))
        return;
    QPointer<QAction> original;
    const auto readNow = QCoreApplication::translate("ReadBookActionProxy", "Read now");
    for (auto *candidate : menu->actions()) {
        auto *widgetAction = qobject_cast<QWidgetAction *>(candidate);
        auto *widget = widgetAction ? widgetAction->defaultWidget() : nullptr;
        if (!widget)
            continue;
        for (auto *label : widget->findChildren<QLabel *>())
            if (label->text() == readNow) {
                original = candidate;
                break;
            }
        if (original)
            break;
    }
    if (!original || !original->isEnabled())
        return;
    static const auto item =
            symbol<QWidget *(*)(void *, QMenu *, const QString &, bool, bool, const QString &)>(
                    "_ZN28AbstractNickelMenuController18createMenuTextItemEP5QMenuRK7QStringbbS4_");
    static const auto action = symbol<QAction *(*)(void *, QMenu *, QWidget *, bool, bool, bool)>(
            "_ZN22AbstractMenuController12createActionEP5QMenuP7QWidgetbbb");
    if (!item || !action)
        return;
    const OpeningChoice choice{ identity, useKobalt };
    auto *widget = item(controller, menu,
                        (choice.kobalt ? strings::get("native_ui.read_with_kobalt")
                                       : strings::get("native_ui.read_with_nickel")),
                        false, false, "alternativeReaderAction");
    if (!widget)
        return;
    widget->setObjectName("alternativeReaderAction");
    auto *alternate = action(controller, menu, widget, true, true, true);
    if (!alternate) {
        widget->deleteLater();
        return;
    }
    auto actions = menu->actions();
    actions.removeAll(alternate);
    const int next = actions.indexOf(original) + 1;
    menu->removeAction(alternate);
    menu->insertAction(next < actions.size() ? actions[next] : nullptr, alternate);
    // The existing separator now follows the alternate action. Keep the
    // native separation between Read now and the inserted action as well.
    menu->insertSeparator(alternate);
    QObject::connect(alternate, &QAction::triggered, menu, [original, choice] {
        if (!original)
            return;
        // Nickel may finish authorization asynchronously. Consume this once at
        // its reader handoff, or discard it before another user action.
        pendingChoice = std::make_unique<OpeningChoice>(choice);
        original->trigger();
    });
}
} // namespace
} // namespace kobalt
