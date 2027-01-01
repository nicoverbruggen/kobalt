#include "hosts/desktop/window.h"
#include "app/reader/window/reader_p.h"
#include "app/reader/views/reading_page.h"
#include <QTest>
#include <QGraphicsView>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <QFile>
#include <QDir>
#include "assets/assets.h"
#include "publication/book_provider.h"
#include "assets/bundled_fonts.h"
#include "ui/style/fonts.h"
#include "ui/style/scale.h"
#include "tests/support/literary_book.h"
#include <QApplication>
#include <type_traits>

namespace kobalt::reader {
struct ReaderTestAccess
{
    static HighlightSession *marks(ReaderWindow *r)
    {
        return static_cast<Reader *>(r)->highlights.get();
    }

    static ReaderSession *get(ReaderWindow *r) { return static_cast<Reader *>(r)->session; }
};
} // namespace kobalt::reader

namespace {
using namespace kobalt;

// The same driver is built against both reader revisions. Ordinary
// journey anchors have no footnote citation.
template <typename Session, typename Done>
void mapAnchor(Session *session, const QString &anchor, Done done)
{
    if constexpr (std::is_invocable_v<decltype(&Session::returnPage), Session *, QString, QString,
                                      Done>)
        session->returnPage(anchor, QString(), done);
    else
        session->returnPage(anchor, done);
}

struct Journey
{
    desktop::Window *window;
    QString dir, book, error;
    QJsonObject steps;

    ReaderWindow *readerWindow() { return window->readerWindow(); }

    ReaderSession *session() { return reader::ReaderTestAccess::get(readerWindow()); }

    QJsonObject state() { return readerWindow()->automation().inspect(); }

    QString pos() { return state()["position"].toString(); }

    bool ready()
    {
        return readerWindow() && readerWindow()->isVisible()
                && readerWindow()->readyForPresentation() && !readerWindow()->automation().busy()
                && !readerWindow()->automation().closeGuardActive();
    }

    void record(QString step, QJsonObject data = {}) { steps[step] = data; }

    void wait(QString name, std::function<bool()> f, int ms = 15000)
    {
        if (!QTest::qWaitFor([&] { return !error.isEmpty() || f(); }, ms) || !error.isEmpty()) {
            record("failed",
                   { { "action", name },
                     { "error", error },
                     { "state", readerWindow() ? state() : QJsonObject{} } });
            throw name;
        }
    }

    QWidget *widget(QString id)
    {
        if (readerWindow())
            for (auto *t : readerWindow()->findChildren<QWidget *>(id))
                if (t->isVisible() && t->isEnabled())
                    return t;
        return nullptr;
    }

    void tap(QString id, bool corner = false)
    {
        wait(
                "visible " + id,
                [&] { return widget(id) && !readerWindow()->automation().closeGuardActive(); },
                5000);
        auto *t = widget(id);
        QPoint p = t->rect().center();
        if (corner)
            p = static_cast<ReadingPage *>(t)->bookmarkCorner().center();
        else if (id == "readingPage")
            for (int d : { 2, 3, 4, 5 }) {
                QPoint candidate(p.x(), t->height() / d);
                if (readerWindow()->childAt(t->mapTo(readerWindow(), candidate)) == t) {
                    p = candidate;
                    break;
                }
            }
        auto *c = window->findChild<QGraphicsView *>();
        if (!c)
            throw QString("missing view");
        auto point = c->mapFromScene(t->mapTo(readerWindow(), p));
        if (!c->viewport()->rect().contains(point))
            throw QString("outside viewport ") + id;
        QTest::mouseClick(c->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    }

    QString shot(QString step, QString anchor = {})
    {
        wait("settle " + step, [&] { return ready(); });
        auto summary = std::make_shared<PageSummary>();
        auto done = std::make_shared<bool>(false);
        session()->pageSummary(session()->page(), [=](PageSummary a) {
            *summary = a;
            *done = true;
        });
        wait("summary " + step, [&] { return *done; });
        QJsonObject a = state(), out;
        for (auto k : { "chapter_title", "position", "page", "pages", "font_pixels", "line_spacing",
                        "margin_pixels", "bookmarked", "bookmark_count", "highlight_count",
                        "chapters", "viewport_width", "viewport_height", "reading_top",
                        "reading_bottom", "book_fraction" })
            out[k] = a[k];
        out["start"] = session()->pageStart();
        // Keep only the identity and source range. Annotation text can be lazy.
        const auto &highlights = reader::ReaderTestAccess::marks(readerWindow())->highlights();
        if (highlights.size() == 1) {
            const auto &mark = highlights.constFirst();
            out["highlight_id"] = mark.id;
            out["highlight_start"] = mark.start;
            out["highlight_end"] = mark.end;
            if (step == "marked" || step == "reopen" || step == "jump") {
                auto selected = std::make_shared<QString>();
                *done = false;
                session()->textRange(mark.start, mark.end, [=](TextRange range) {
                    *selected = range.text;
                    *done = true;
                });
                wait("resolve highlight", [&] { return *done; });
                if (selected->isEmpty())
                    throw QString("highlight has no text");
                out["highlight_text"] = *selected;
            }
        }
        out["text"] = summary->excerpt.left(180);
        out["title"] = summary->chapter;
        auto img = session()->image().convertToFormat(QImage::Format_RGB32);
        out["pixels"] = QString::fromLatin1(
                QCryptographicHash::hash(
                        QByteArrayView(reinterpret_cast<const char *>(img.constBits()),
                                       img.sizeInBytes()),
                        QCryptographicHash::Sha256)
                        .toHex());
        out["image_width"] = img.width();
        out["image_height"] = img.height();
        if (img.isNull() || !readerWindow()->grab().save(dir + "/" + step + ".png"))
            throw QString("save image");
        if (!anchor.isEmpty()) {
            auto found = std::make_shared<PassagePage>();
            *done = false;
            mapAnchor(session(), anchor, [=](PassagePage a) {
                *found = a;
                *done = true;
            });
            wait("map " + step, [&] { return *done; });
            out["anchor_page"] = found->start;
            out["anchor_visible"] =
                    !found->start.isEmpty() && found->start == session()->pageStart();
        }
        record(step, out);
        return session()->pageStart();
    }

    void turn(int dir)
    {
        const auto start = session()->pageStart();
        readerWindow()->automation().scriptedPageButton(dir);
        wait("turn " + QString::number(dir),
             [&] { return ready() && session()->pageStart() != start; });
    }

    void change(const QString &panel, const QString &button, const QString &key)
    {
        int before = state()[key].toInt();
        tap("readingPage");
        tap(panel);
        tap(button);
        wait("preview", [&] {
            auto a = state();
            return a["preview_ready"].toBool() && !a["preview_busy"].toBool()
                    && a["preview_settings"].toObject()[key].toInt() != before;
        });
        tap("readingPage");
        wait("apply", [&] {
            return ready() && !state()["appearance_panel_open"].toBool()
                    && state()[key].toInt() != before;
        });
    }

    void open()
    {
        window->openBook(book);
        wait("open", [&] { return ready() && !pos().isEmpty(); }, 60000);
    }

    void close()
    {
        readerWindow()->close();
        wait("close", [&] { return window->idle(); }, 30000);
    }

    void highlight()
    {
        auto word = std::make_shared<AnnotationToken>();
        auto done = std::make_shared<bool>(false);
        session()->annotationPageEdges([word, done](AnnotationPageEdges edges) {
            *word = edges.first;
            *done = true;
        });
        wait("first word", [&] { return *done; });
        if (word->start.isEmpty() || word->text.isEmpty())
            throw QString("missing first word");
        reader::ReaderTestAccess::marks(readerWindow())->save(word->start, word->end);
        wait("save highlight", [&] { return state()["highlight_count"].toInt() == 1; });
    }

    void run(int chapter, QString word, int turns)
    {
        QObject::connect(window, &desktop::Window::bookFailed, window,
                         [this](QString msg) { error = msg; });
        window->resize(850, 1150);
        window->show();
        open();
        if (word.isEmpty()) {
            shot("restart");
            tap("readingPage");
            tap("readingMenuBookmarks");
            tap("bookmark0");
            wait("bookmark jump",
                 [&] { return ready() && !widget("bookmark0") && state()["bookmarked"].toBool(); });
            shot("jump");
            close();
            record("done");
            return;
        }
        shot("opening");
        if (chapter >= 0) {
            tap("readingPage");
            tap("navigationChapters");
            QString id = "chapter" + QString::number(chapter);
            wait("contents", [&] { return widget(id); });
            readerWindow()->grab().save(dir + "/contents.png");
            auto old = pos();
            tap(id);
            wait("chapter", [&] { return ready() && !widget("contents") && pos() != old; }, 30000);
        }
        shot("chapter");
        // Exercise continuous reading without grabbing images between turns.
        QJsonArray pageStarts;
        for (int i = 0; i < turns - 2; ++i) {
            turn(1);
            pageStarts.append(session()->pageStart());
        }
        steps["continuous"] = pageStarts;
        turn(1);
        shot("next");
        turn(1);
        shot("forward");
        turn(-1);
        shot("back");
        turn(1);
        auto anchor = shot("before");
        if (anchor.isEmpty())
            throw QString("missing resize anchor");
        change("navigationText", "appearanceLarger", "font_pixels");
        shot("larger", anchor);
        change("navigationText", "appearanceSmaller", "font_pixels");
        anchor = shot("restored", anchor);
        change("navigationText", "appearanceLooser", "line_spacing");
        anchor = shot("spacing", anchor);
        change("navigationLayout", "appearanceWider", "margin_pixels");
        shot("margins", anchor);
        tap("readingPage", true);
        wait("add bookmark", [&] { return state()["bookmarked"].toBool(); });
        highlight();
        shot("marked");
        close();
        open();
        shot("reopen");
        auto point = std::make_shared<QPoint>(-2, -2);
        readerWindow()->automation().locateText(word, [point](QPoint p) { *point = p; });
        wait("find", [&] { return point->x() != -2 && ready(); }, 60000);
        if (point->x() < 0 || point->y() < 0)
            throw QString("text not found");
        record("find", { { "x", point->x() }, { "y", point->y() } });
        shot("search");
        turn(1);
        shot("saved");
        close();
        record("done");
    }
};

// Both revisions open the very same archive. Reuse the gallery's verified
// source and credits, and exercise the FictionBook importer with the same text.
bool prepare(const QString &root, const QString &out)
{
    QFile catalog(root + "/screenshot-catalog.json");
    if (!catalog.open(QIODevice::ReadOnly))
        return false;
    QJsonObject entry, metadata;
    for (const auto &row : QJsonDocument::fromJson(catalog.readAll()).array())
        if (row.toObject()["language"] == "de")
            entry = row.toObject();
    const auto files = test::literaryBook(root, entry, false, metadata);
    if (files.isEmpty() || !test::writeBook(out, "grimm.epub", files))
        return false;
    QString fb =
            QStringLiteral("<?xml version='1.0' encoding='utf-8'?>"
                           "<FictionBook xmlns='http://www.gribuser.ru/xml/fictionbook/2.0'>"
                           "<description><title-info><book-title>%1</book-title><lang>de</lang>"
                           "</title-info></description><body>")
                    .arg(metadata["title"].toString().toHtmlEscaped());
    for (const auto &item : metadata["chapters"].toArray()) {
        auto chapter = item.toObject();
        fb += "<section><title><p>" + chapter["title"].toString().toHtmlEscaped() + "</p></title>";
        for (const auto &p : chapter["paragraphs"].toArray())
            fb += p.toString()
                          .replace("<br/>", " ")
                          .replace("<b>", "<strong>")
                          .replace("</b>", "</strong>")
                          .replace("<i>", "<emphasis>")
                          .replace("</i>", "</emphasis>");
        fb += "</section>";
    }
    const auto bytes = (fb + "</body></FictionBook>").toUtf8();
    QFile file(out + "/grimm.fb2");
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}
} // namespace

int main(int argc, char **argv)
{
    using namespace kobalt;
    FontCopies copies;
    QApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() == 2 && args[1] == "--supports-fb2")
        return BookProviders().extensions().contains("fb2") ? 0 : 3;
    if (args.size() == 4 && args[1] == "--prepare")
        return prepare(args[2], args[3]) ? 0 : 1;
    if (args.size() != 4 && args.size() != 7)
        return 2;
    const auto profile = args[1];
    app.setStyle("Fusion");
    AssetBundle assets(QStringLiteral(KOBALT_TEST_ASSETS), QStringLiteral(KOBALT_VERSION));
    if (!assets.available() || !ui::initializeInterfaceFonts(assets))
        return 2;
    readingPpi.store(300);
    ui::setDensity(300);
    app.setFont(ui::interfaceFont());
    desktop::Window window(
            storage::Paths{ profile + "/config" }, engineFontInputs(assets, {}, profile + "/fonts"),
            placeholderFontFamily(assets, copies), [] { return QStringLiteral("09:00"); });
    Journey journey{ &window, args[3], args[2], {}, {} };
    // Desktop workers drain on aboutToQuit, as in the actual reader.
    QTimer::singleShot(0, &app, [&] {
        int result = 0;
        try {
            journey.run(args.value(4).toInt(), args.value(5), args.value(6).toInt());
        } catch (const QString &failure) {
            qCritical() << failure;
            window.grab().save(journey.dir + "/failed.png");
            journey.steps["error"] = failure;
            // Match normal desktop shutdown after a failed open.
            app.setQuitOnLastWindowClosed(false);
            window.close();
            if (!QTest::qWaitFor([&] { return window.idle(); }, 10000))
                qCritical() << "Desktop reader did not drain after failure";
            result = 1;
        }
        QObject::disconnect(&window, &desktop::Window::bookFailed, &window, nullptr);
        app.exit(result);
    });
    const int result = app.exec();
    QFile file(journey.dir + "/steps.json");
    const auto bytes = QJsonDocument(journey.steps).toJson();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.flush())
        return 2;
    return result;
}
