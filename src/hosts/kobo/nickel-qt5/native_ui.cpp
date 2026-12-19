#include "browser_layout.h"
#include "support/qt_compat.h"
#include "hosts/kobo/common/native_symbol.h"
#include "hosts/kobo/common/native_ui.h"
#include "support/diagnostics.h"
#include <QApplication>
#include <QUrl>
#include <QWidget>
#include "hosts/kobo/common/native_lifecycle.h"
#include "hosts/kobo/common/browser_handoff.h"
#include "platform/api/reader_host_services.h"
#include <link.h>
#include <new>
#include <cstddef>
#include <cstdint>
#include <QFont>
#include <QGuiApplication>
#include <QScreen>
#include <QPointer>
#include <NickelHook.h>
#include <QKeyEvent>
#include <QLocale>
#include <QSettings>
#include <QTime>
#include <QCoreApplication>
#include <QThread>
#include <QVariant>
#include <dlfcn.h>

namespace kobalt {
QStringList nativeReaderFontFamilies()
{
    if (!qApp || QThread::currentThread() != qApp->thread())
        return {};
    static const auto shared = symbol<void *(*)()>("_ZN11FontManager14sharedInstanceEv");
    static const auto bundled =
            symbol<QStringList (*)(void *)>("_ZN11FontManager19bundledFontFamiliesEv");
    static const auto setup = symbol<void (*)(QStringList &)>(
            "_ZN14N3FontTypeUtil19commonDropdownSetupER11QStringList");
    if (!shared || !bundled || !setup)
        return {};
    auto *manager = shared();
    if (!manager)
        return {};
    // Fontickel supplies the active mode's bundled families. The native dropdown
    // then combines sources and applies its locale ordering. Keep only built-ins.
    const auto installed = bundled(manager);
    QStringList offered;
    setup(offered);
    QStringList result;
    for (const auto &family : offered)
        if (installed.contains(family) && !result.contains(family))
            result.append(family);
    return result;
}

bool nativeReaderHasPageButtons()
{
    static const auto current = symbol<const void *(*)()>("_ZN6Device16getCurrentDeviceEv");
    static const auto buttons = symbol<bool (*)(const void *)>("_ZNK6Device16hasPagingButtonsEv");
    const auto *device = current ? current() : nullptr;
    return device && buttons && buttons(device);
}

bool nativeReaderReverseLandscapeButtons()
{
    static const auto current = symbol<const void *(*)()>("_ZN6Device16getCurrentDeviceEv");
    static const auto bw = symbol<bool (*)(const void *)>("_ZNK6Device11isSpaKoboBWEv");
    const auto *device = current ? current() : nullptr;
    return device && bw && bw(device);
}

bool nativePageButtonsRotated()
{
    // The buttons sit on one edge of the device. Turned upside down, the lower
    // button is the physically upper one, so the pair swaps.
    const auto *screen = QGuiApplication::primaryScreen();
    return screen
            && (screen->orientation() == Qt::InvertedPortraitOrientation
                || screen->orientation() == Qt::InvertedLandscapeOrientation);
}

int nativePageButtonDirection(QKeyEvent *event)
{
    // Firmware 4.46 exports no button mapping. In its stock reader the lower
    // button, F24, turns forward unless the Reading setting inverts the pair.
    const int key = event->key();
    if (key == Qt::Key_Left || key == Qt::Key_Up)
        return -1;
    if (key == Qt::Key_Right || key == Qt::Key_Down)
        return 1;
    if (key != Qt::Key_F23 && key != Qt::Key_F24)
        return 0;
    const bool inverted = nativeInvertedPageButtons();
    return (key == Qt::Key_F24) != (inverted != nativePageButtonsRotated()) ? 1 : -1;
}

bool nativeReaderSleepScreenAvailable()
{
    const auto currentDevice = symbol<const void *(*)()>("_ZN6Device16getCurrentDeviceEv");
    return currentDevice && currentDevice();
}

QString nativeReaderCoverPath(const void *volume, NativeCoverSize size)
{
    const auto currentDevice = symbol<const void *(*)()>("_ZN6Device16getCurrentDeviceEv");
    const auto imageId = symbol<QString (*)(const void *)>("_ZNK7Content10getImageIdEv");
    const auto defaultCover =
            symbol<bool (*)(const QString &)>("_ZN5Image19isDefaultCoverImageERK7QString");
    const auto fileName = symbol<QString (*)(const void *, const void *, const QString &)>(
            "_ZN5Image11getFileNameERK6DeviceRK6VolumeRK7QString");
    if (!nativeReaderSleepScreenAvailable() || !volume || !currentDevice || !imageId
        || !defaultCover || !fileName) {
        return {};
    }
    const auto *device = currentDevice();
    const auto id = imageId(volume);
    if (!device || id.isEmpty() || defaultCover(id)) {
        return {};
    }
    // Nickel resolves internal and removable-storage caches for this volume.
    return fileName(device, volume,
                    size == NativeCoverSize::Grid ? QStringLiteral("N3_LIBRARY_GRID")
                                                  : QStringLiteral("N3_FULL"));
}

QString nativeReaderClock()
{
    return nativeReaderTime(QTime::currentTime());
}

QString nativeReaderTime(QTime time)
{
    const QLocale locale;
    auto format = locale.timeFormat(QLocale::ShortFormat);
    // These native methods return the native section name and locale default.
    // sectionName does not access its instance. Read the same file as Settings.
    static const auto section = symbol<const QLatin1String &(*)(const void *)>(
            "_ZNK19ApplicationSettings11sectionNameEv");
    static const auto twelveHour = symbol<bool (*)()>("_ZN8TimeUtil13is12HourClockEv");
    QSettings settings("/mnt/onboard/.kobo/Kobo/Kobo eReader.conf", QSettings::IniFormat);
    const bool use24 = section && twelveHour
            ? settings.value(QString(section(nullptr)) + "/is24HourClock", !twelveHour()).toBool()
            : !format.contains("AP", Qt::CaseInsensitive);
    if (use24) {
        format.remove(" AP", Qt::CaseInsensitive).remove("AP", Qt::CaseInsensitive);
    } else if (!format.contains("AP", Qt::CaseInsensitive)) {
        format.replace("HH", "h").replace("H", "h");
        format += " AP";
    }
    auto text = locale.toString(time, format.trimmed());
    if (!use24) {
        for (const auto &period : { locale.amText(), locale.pmText() }) {
            if (!period.isEmpty() && text.endsWith(period, Qt::CaseInsensitive)) {
                const int start = text.size() - period.size();
                text = text.left(start).trimmed() + ' ' + text.mid(start);
                break;
            }
        }
    }
    return text;
}

QFont nativeReaderUiFont()
{
    // Nickel's clock and navigation controls use this firmware font alias.
    // QApplication's default and an unstyled native label use other families.
    QFont font = QApplication::font();
    font.setFamily("DefaultSansSerif");
    return font;
}
} // namespace kobalt

namespace kobalt {
namespace {
struct BrowserApi
{
    void (*construct)(void *, QObject *) =
            symbol<decltype(construct)>("_ZN22BrowserWorkflowManagerC1EP7QObject");
    void (*open)(void *, bool, const QUrl &, const QString &) =
            symbol<decltype(open)>("_ZN22BrowserWorkflowManager11openBrowserEbRK4QUrlRK7QString");

    size_t verifiedSize() const
    {
        if (!construct || !open)
            return 0;
        const auto entry = reinterpret_cast<uintptr_t>(construct);
        const auto start = entry & ~uintptr_t(1);
        Dl_info info{};
        void *extra = nullptr;
        const auto &signature = nickel_qt5::browserConstructor();
        if (!(entry & 1)
            || !dladdr1(reinterpret_cast<void *>(construct), &info, &extra, RTLD_DL_SYMENT)
            || !extra || static_cast<const ElfW(Sym) *>(extra)->st_size != signature.size)
            return 0;

        const auto memory = nfx::ModuleMemory::containing(reinterpret_cast<void *>(construct));
        const auto opener = reinterpret_cast<uintptr_t>(open) & ~uintptr_t(1);
        if (!memory.contains(opener, 2, nfx::Read | nfx::Execute)
            || !nfx::matchesCode(memory, start, signature, [](const char *name) {
                   return reinterpret_cast<uintptr_t>(dlsym(RTLD_DEFAULT, name));
               }))
            return 0;
        return 20;
    }

    const size_t bytes = verifiedSize();
};

const BrowserApi &browserApi()
{
    static const BrowserApi value;
    return value;
}

// Nickel can retain the URL and CSS while connecting to Wi-Fi. Keep both with
// the workflow manager until application shutdown, rather than on the stack.
struct BrowserRequest : QObject
{
    explicit BrowserRequest(const QUrl &value) : QObject(qApp), handoff(this), url(value) { }

    BrowserHandoff handoff;
    QUrl url;
    QString css;
    QObject *manager = nullptr;
};
} // namespace

bool nativeReaderBrowserAvailable()
{
    return qApp && QThread::currentThread() == qApp->thread() && browserApi().bytes;
}

bool nativeReaderOpenBrowser(const QUrl &url, QWidget *reader, BrowserMode mode)
{
    if (!nativeReaderBrowserAvailable() || !url.isValid() || url.host().isEmpty()
        || (url.scheme() != "http" && url.scheme() != "https"))
        return false;
    static QPointer<BrowserRequest> request;
    if (!request) {
        request = new BrowserRequest(url);
        void *memory = ::operator new(browserApi().bytes, std::nothrow);
        if (!memory) {
            delete request.data();
            return false;
        }
        try {
            browserApi().construct(memory, request);
        } catch (...) {
            ::operator delete(memory);
            delete request.data();
            return false;
        }
        request->manager = static_cast<QObject *>(memory);
    }
    request->url = url;
    const bool modal = mode == BrowserMode::Modal;
    request->handoff.begin(reader, [] { return !NativeLifecycle::suspended(); }, modal);
    browserApi().open(request->manager, modal, request->url, request->css);
    request->handoff.check();
    return true;
}
} // namespace kobalt
