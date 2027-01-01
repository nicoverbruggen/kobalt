#include "ui/dialogs/modal_overlay.h"
#include "ui/controls/buttons/caption_button.h"
#include "fixture.h"

namespace desktop_tests {
EngineFontInputs fixtureFonts(QString sideloadDirectory)
{
    // Bundled assets are immutable fixtures. Only each profile's optional
    // sideload directory changes between rows of a test matrix.
    static const auto bundled = engineFontInputs(*assets, {}, {});
    auto inputs = bundled;
    inputs.sources.sideloadDirectories = QStringList{ std::move(sideloadDirectory) };
    return inputs;
}

QString fixturePlaceholder()
{
    static const auto family = placeholderFontFamily(*assets, *copies);
    return family;
}

test::BookFiles columnPairsBook(int before)
{
    // One paragraph is one column. The second chapter is large enough to
    // be loaded by itself, so it pairs its columns from its own start.
    const auto columns = [](const QByteArray &name, int count, const QByteArray &padding) {
        QByteArray body;
        for (int column = 0; column < count; ++column)
            body += "<p style='page-break-before:always'>" + name + ' ' + QByteArray::number(column)
                    + ". " + QByteArray("A short column. ").repeated(3) + "</p>";
        return test::publisherHtml(body + padding);
    };
    return test::publisherPackage(
            "en", "Column pairs",
            { { "first.xhtml", columns("First", before, {}) },
              { "second.xhtml",
                columns("Second", 16, "<!--" + QByteArray("padding ").repeated(40000) + "-->") } },
            "<itemref idref='first.xhtml'/><itemref idref='second.xhtml'/>");
}

bool createBook(const QString &directory, const QString &filename)
{
    // A small, offline EPUB with the same text used by the former desktop tests.
    const QString paragraph =
            "A reader keeps the chapter ready. Changing the size of the words should preserve "
            "the passage. We can turn the page, visit another chapter, and return to the same place. ";
    QMap<QString, QByteArray> files;
    files["mimetype"] = "application/epub+zip";
    files["META-INF/container.xml"] =
            "<container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
            "<rootfiles><rootfile full-path=\"book.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>";
    QString manifest, spine, navigation;
    QStringList chapterEntries;
    const bool illustrated = filename == "later-images.epub";
    const bool nonlinear = filename == "publisher-non-linear.epub";
    const bool vertical = filename == "formatting-unsupported-writing.epub";
    const bool pageWarning = filename == "formatting-page-warning.epub";
    if (illustrated) {
        QImage image(64, 80, QImage::Format_RGB32);
        image.fill(Qt::red);
        QBuffer buffer(&files["image.png"]);
        if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG"))
            return false;
    }
    for (int chapter = 1; chapter <= 3; ++chapter) {
        const auto name = QString("c%1.xhtml").arg(chapter);
        QString body = QString("<h1>Chapter %1</h1>").arg(chapter);
        if (nonlinear && chapter == 2)
            body += "<p>Nonlinearspine</p>";
        if (illustrated && chapter == 2)
            body += "<p><img src=\"image.png\" alt=\"A red image\"/></p>";
        for (int index = 0; index < 30; ++index) {
            body += "<p>" + paragraph.repeated(3) + "</p>";
        }
        if (pageWarning)
            body = "<p>First supported page.</p>"
                   "<p style='page-break-before:always;writing-mode:sideways-rl;padding-top:25%'>This visible paragraph uses an unsupported writing mode. The warning applies to this page.</p>"
                   "<p style='page-break-before:always'>Last supported page.</p>";
        const QString style = vertical ? " style=\"writing-mode:sideways-lr\"" : "";
        files[name] =
                ("<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Chapter</title></head><body"
                 + style + ">" + body + "</body></html>")
                        .toUtf8();
        manifest += QString("<item id=\"c%1\" href=\"%2\" media-type=\"application/xhtml+xml\"/>")
                            .arg(chapter)
                            .arg(name);
        spine += QString("<itemref idref=\"c%1\"%2/>")
                         .arg(chapter)
                         .arg(nonlinear && chapter == 2 ? " linear=\"no\"" : "");
        chapterEntries.append(
                QString("<navPoint id=\"n%1\" playOrder=\"%1\"><navLabel><text>Chapter %1</text>"
                        "</navLabel><content src=\"%2\"/></navPoint>")
                        .arg(chapter)
                        .arg(name));
    }
    navigation = chapterEntries.join(QString());
    if (filename == "nested-chapters.epub")
        navigation = "<navPoint id='part1'><navLabel><text>Part I: The journey</text></navLabel>"
                     "<content src='c1.xhtml'/>"
                + chapterEntries[0] + chapterEntries[1]
                + "</navPoint><navPoint id='part2'><navLabel><text>Part II: The return</text>"
                  "</navLabel><content src='c3.xhtml'/>"
                + chapterEntries[2] + "</navPoint>";
    if (illustrated)
        manifest += "<item id=\"image\" href=\"image.png\" media-type=\"image/png\"/>";
    files["book.opf"] =
            ("<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"2.0\" unique-identifier=\"uid\">"
             "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"uid\">kobalt-fixture</dc:identifier>"
             "<dc:title>Native reader fixture</dc:title><dc:language>en</dc:language><dc:creator>Kobalt</dc:creator></metadata>"
             "<manifest>"
             + manifest
             + "<item id=\"ncx\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/></manifest>"
               "<spine toc=\"ncx\">"
             + spine + "</spine></package>")
                    .toUtf8();
    if (filename == "guided.epub" || filename == "semantic.epub") {
        // Twenty paragraphs remain in the start item and fifteen precede the end.
        int split = files["c2.xhtml"].indexOf("<p>");
        for (int i = 0; i < 10; ++i)
            split = files["c2.xhtml"].indexOf("<p>", split + 1);
        files["c2.xhtml"].insert(
                split,
                "<section id='body' xmlns:e='http://www.idpf.org/2007/ops' e:type='bodymatter'>");
        files["c2.xhtml"].replace("</body>", "</section></body>");
        int appendix = files["c3.xhtml"].indexOf("<p>");
        for (int i = 0; i < 15; ++i)
            appendix = files["c3.xhtml"].indexOf("<p>", appendix + 1);
        files["c3.xhtml"].insert(
                appendix,
                "<section id='back' xmlns:e='http://www.idpf.org/2007/ops' e:type='backmatter'>");
        files["c3.xhtml"].replace("</body>", "</section></body>");
        if (filename == "guided.epub")
            files["book.opf"].replace(
                    "</package>",
                    "<guide><reference type='text' href='c2.xhtml#body'/><reference type='index' href='c3.xhtml#back'/></guide></package>");
        else
            files["book.opf"].replace("version=\"2.0\"", "version=\"3.0\"");
    }
    if (filename == "boundary-anchors.epub") {
        auto &doc = files["c3.xhtml"];
        for (int n = 2; n >= 1; --n) {
            const int where = doc.indexOf("<p>", n * doc.size() / 3);
            doc.replace(where, 3,
                        "<p style='page-break-before:always' id='a" + QByteArray::number(n) + "'>");
        }
        // Both rows point inside the same unopened spine item.
        navigation = chapterEntries[0] + chapterEntries[2]
                + "<navPoint><navLabel><text>Body</text></navLabel><content src='c3.xhtml#a1'/></navPoint>"
                  "<navPoint><navLabel><text>Appendix</text></navLabel><content src='c3.xhtml#a2'/></navPoint>";
        files["book.opf"].replace("version=\"2.0\"", "version=\"3.0\"");
        files["book.opf"].replace(
                "</manifest>",
                "<item id='nav' properties='nav' media-type='application/xhtml+xml' href='nav.xhtml'/></manifest>");
        files["nav.xhtml"] =
                "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:e='http://www.idpf.org/2007/ops'><body>"
                "<nav e:type='toc'><ol><li><span>Opening</span><ol><li><a href='c1.xhtml'>First</a></li></ol></li><li><a href='c3.xhtml'>Last item</a></li><li><a href='c3.xhtml#a1'><img src='image.png' alt='Body'/></a></li><li><a href='c3.xhtml#a2'>Appendix</a></li></ol></nav><nav e:type='landmarks'><ol><li><a e:type='bodymatter' href='c3.xhtml#a1'>Begin</a></li>"
                "<li><a e:type='backmatter' href='c3.xhtml#a2'>End</a></li></ol></nav></body></html>";
    }
    files["toc.ncx"] =
            ("<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" version=\"2005-1\"><head>"
             "<meta name=\"dtb:uid\" content=\"kobalt-fixture\"/></head><docTitle><text>Native reader fixture</text>"
             "</docTitle><navMap>"
             + navigation + "</navMap></ncx>")
                    .toUtf8();
    return writeBook(directory, filename, files);
}

bool copyAsOtherBook(const QString &from, const QString &to)
{
    QFile source(from), target(to);
    if (!source.open(QIODevice::ReadOnly) || !target.open(QIODevice::WriteOnly))
        return false;
    // The file name as a comment at the end of the archive changes its fingerprint.
    auto bytes = source.readAll();
    const int end = bytes.lastIndexOf("PK\5\6");
    const auto name = QFileInfo(to).fileName().toUtf8();
    if (end < 0 || bytes.size() != end + 22 || name.size() > 127)
        return false;
    bytes[end + 20] = char(name.size());
    bytes += name;
    return target.write(bytes) == bytes.size();
}

bool largeTextVariant()
{
    const char *tag = QTest::currentDataTag();
    return tag && QByteArray(tag).endsWith("-large");
}

// Defines every word, so lookups reach My Words without an installed dictionary.
class DefiningDictionary final : public DictionaryService
{
public:
    QVector<DictionaryChoice> choices() const override
    {
        return { { "fixture", "English fixture", "en", true } };
    }

    bool select(const QString &, const QString &, QString *) override { return true; }

    DictionaryResult lookup(const QString &, const QString &word) override
    {
        DictionaryResult result;
        result.word = word;
        result.received = result.restored = true;
        result.dictionary = "English fixture";
        result.dictionaryId = "fixture";
        // A name from the book has no entry.
        if (word != "Kaladin")
            result.html = "<p><b>" + word.toHtmlEscaped()
                    + "</b> A word the test dictionary defines.</p>";
        return result;
    }
};

void defineEveryWord(ReaderHostServices &services)
{
    services.integrations.dictionary = [] { return std::make_unique<DefiningDictionary>(); };
}

// Invented books and authors exercise series, sorting and cover layouts.
// The missing folder keeps the start-up check from rescanning the books.
void Fixture::prepareLibrary(bool reading, bool recentBooks)
{
    struct Run
    {
        const char *series, *author;
        QStringList titles;
        QColor color;
        double megabytes;
    };

    const QVector<Run> runs{
        { "The Neralis Cycle",
          "Aven Teral",
          { "Lanterns over Neralis", "The Glass Orchard", "A Map of Quiet Rivers",
            "The Seventh Weather", "When the Copper Moons Return" },
          QColor("#1e3a5a"),
          9 },
        { "The Clockwork Marsh",
          "Mira Vennik",
          { "The Clockwork Marsh", "The Brass Heron", "An Invitation from the Tides",
            "The Silent Ferry", "Twelve Keys for Winter", "The Cartographer's Bell",
            "Where the Moss Remembers", "A Door beneath the Rain" },
          QColor("#c04a6a"),
          1.2 },
        { "The Amber Compass",
          "Oren Kelwick",
          { "North of the Amber Compass", "A Crown of Paper Birds", "The Travelling Harbour",
            "The Last Bridge to Velora", "The Compass Comes Home" },
          QColor("#2a3a8a"),
          0.8 },
        { "Postcards from Tessel",
          "Sela Dornet",
          { "A Small Trouble in Tessel", "The Mayor's Missing Tuesday",
            "Tea with the Weather Bureau", "The Unlicensed Comet", "A Parcel for Yesterday",
            "The Museum of Almost Everything", "Three Unreasonable Umbrellas", "The Midnight Queue",
            "The Borrowed Lighthouse", "A Very Local Eclipse", "The Committee for Lost Socks",
            "Tessel at Closing Time" },
          QColor("#3a6a2a"),
          0.6 },
        { "The Veylan Routes",
          "Jorin Astrel",
          { "Departure from Veylan", "The Empty Transit", "Signals through the Salt",
            "The Long Way to Oravel", "All Routes Lead to Morning" },
          QColor("#5a3a1a"),
          3 },
        { "",
          "Aven Teral",
          { "The Orchard beyond the Weather", "A House for Unwritten Letters" },
          QColor("#6a2a2a"),
          2 },
    };
    QDir().mkpath(directory.path() + "/library-covers");
    QJsonArray books;
    int number = 0;
    for (const auto &run : runs)
        for (int i = 0; i < run.titles.size(); ++i, ++number) {
            const auto key = QString("/kobalt-fixture-library/%1.epub").arg(number);
            const auto cover = QString("cover-%1.png").arg(number);
            QImage image(240, 360, QImage::Format_RGB32);
            image.fill(run.color.lighter(100 + 12 * (i % 4)));
            QPainter painter(&image);
            painter.setPen(Qt::white);
            painter.setFont(QFont(ui::interfaceFont().family(), 22));
            painter.drawText(image.rect().adjusted(16, 16, -16, -16),
                             Qt::AlignTop | Qt::TextWordWrap, run.titles[i]);
            painter.end();
            image.save(directory.path() + "/library-covers/" + cover);
            QJsonObject book{ { "key", key },
                              { "folder", "/kobalt-fixture-library" },
                              { "name", run.titles[i] + ".epub" },
                              { "title", run.titles[i] },
                              { "author", run.author },
                              { "cover", cover },
                              { "size", run.megabytes * (1 + i % 3) * 1024 * 1024 },
                              { "added", double(1700000000000LL + number * 1000) },
                              { "metadata", library::metadataVersion } };
            if (*run.series) {
                book["series"] = run.series;
                book["series_index"] = i + 1;
            }
            // Reading the first series: two finished, the third in progress.
            if (reading && number < 3) {
                book["opened"] = double(1710000000000LL + number * 1000);
                book["percent"] = number < 2 ? 100 : 38;
                book["finished"] = number < 2;
            }
            if (recentBooks && number < 14) {
                const auto path = directory.filePath(QString::number(number) + ".epub");
                QVERIFY(QFile::copy(desktop_tests::book, path));
                book["key"] = path;
                // Keep the familiar five titles first, with more books for wide screens.
                const int order = number < 3 || number == 5 || number == 13 ? number + 14 : number;
                book["opened"] = double(1710000000000LL + order * 1000);
                book["percent"] = (number * 17 + 12) % 100;
                book["finished"] = false;
            }
            books.append(book);
        }
    storage::writeJson(directory.path() + "/library.json",
                       QJsonObject{ { "schema", 1 },
                                    { "folders",
                                      QJsonArray{ QJsonObject{ { "key", "/kobalt-fixture-library" },
                                                               { "label", "Books" } } } },
                                    { "books", books } });
}

void variants()
{
    QTest::addColumn<int>("preset");
    QTest::addColumn<bool>("dark");
    for (int preset : { 0, 1, 2 }) {
        for (bool dark : { false, true }) {
            QTest::newRow(qPrintable(QString("%1-%2").arg(preset).arg(dark ? "dark" : "light")))
                    << preset << dark;
        }
    }
}

void selectPreview(Fixture &fixture, int preset)
{
    auto *picker = fixture.window.findChild<QComboBox *>("desktopScreenPicker");
    auto *rotate = fixture.window.findChild<QAction *>("desktopRotateDevice");
    picker->setCurrentIndex(preset == 4 ? 1 : preset == 5 ? 3 : preset);
    if (rotate->isChecked() != (preset == 4 || preset == 5))
        rotate->trigger();
}

bool runLightTimers(QWidget *reader)
{
    for (const char *name : { "lightFeedbackTimer", "brightnessHideTimer" }) {
        auto *timer = reader->findChild<QTimer *>(name);
        if (!timer)
            return false;
        if (timer->isActive()) {
            timer->stop();
            QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection);
        }
    }
    QCoreApplication::processEvents();
    return true;
}

bool phonePreset(int preset)
{
    return preset == 3 || preset == 5;
}

void advanceIntoBody(Fixture &fixture)
{
    // Capture narrative text as well as the chapter-opening typography.
    QVERIFY(fixture.turnPage(1));
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page && hasText(page->image));
}

void seedSavedWords(Fixture &fixture)
{
    QSignalSpy reopened(&fixture.window, &desktop::Window::bookOpened);
    const auto current = fixture.state();
    const auto position = current.value("position").toString();
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    const auto key = BookmarkStore::bookKey(current.value("book").toString(),
                                            current.value("fingerprint").toString().toLatin1());
    const auto day = QDateTime::fromString("2026-10-28T12:00:00Z", Qt::ISODate).toMSecsSinceEpoch();

    struct Entry
    {
        const char *book, *title, *word, *chapter, *context, *definition;
        int lookups;
    };

    const Entry entries[] = {
        { nullptr, nullptr, "legibility", "Prologue — The Firm",
          "Within were proofs pinned to walls, drawers full of rejected alphabets, invoices of uncertain legibility, and three machines.",
          "<p><b>legibility</b> The quality of being clear enough to read; how easily the letters of a text can be told apart.</p>",
          1 },
        { nullptr, nullptr, "unembarrassed", "Prologue — The Firm",
          "Mr. Trevelyan held, with unembarrassed seriousness, that type was not decoration but voice.",
          "<p><b>unembarrassed</b> <i>adjective</i></p><ol><li>Not feeling or showing awkwardness, shyness or shame.</li>"
          "<li>Free from difficulty or obstruction.</li></ol>",
          3 },
        { nullptr, nullptr, "Kaladin", "Prologue — The Firm",
          "Kaladin had never trusted a typeface he could not pronounce.", "", 1 },
        { "file-orchard", "The Glass Orchard", "espalier", "Chapter 3 — The South Wall",
          "Along the south wall the old pears stood in espalier, their arms pinned flat to the brick.",
          "<p><b>espalier</b> A fruit tree trained to grow flat against a wall or frame.</p>", 2 },
    };
    {
        SavedWords words(fixture.paths.directory);
        int day_offset = 0;
        for (const auto &entry : entries) {
            SavedWord word;
            word.book = entry.book ? QString::fromLatin1(entry.book) : key;
            word.word = QString::fromUtf8(entry.word);
            word.title = entry.title ? QString::fromUtf8(entry.title)
                                     : QStringLiteral("Trevelyan's Type Tester");
            word.author = QStringLiteral("Aven Teral");
            word.fingerprint =
                    entry.book ? QString(64, 'e') : current.value("fingerprint").toString();
            word.sourceKey = entry.book ? QStringLiteral("/missing/orchard.epub") : QString(book);
            word.chapter = QString::fromUtf8(entry.chapter);
            word.context = QString::fromUtf8(entry.context);
            word.definition = QString::fromUtf8(entry.definition);
            word.dictionary = QStringLiteral("English fixture");
            word.position = entry.book ? QString() : position;
            word.created = word.lookedUp = day - qint64(day_offset++) * 86400000;
            for (int i = 0; i < entry.lookups; ++i)
                words.record(word);
        }
    }
    fixture.window.openBook(book);
    QTRY_COMPARE(reopened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
}

void fixBookmarkDates(Fixture &fixture)
{
    QSignalSpy reopened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    const auto current = fixture.state();
    BookmarkStore store(fixture.paths.annotations(), current.value("book").toString(),
                        current.value("fingerprint").toString().toLatin1(), "Fixture",
                        fixture.paths.database());
    QVERIFY(store.load());
    auto entries = store.bookmarks();
    for (auto &entry : entries)
        entry.created = QDateTime::fromString("2000-01-01T12:00:00Z", Qt::ISODate).toUTC();
    store.setBookmarks(entries);
    QVERIFY(store.save());
    fixture.window.openBook(book);
    QTRY_COMPARE(reopened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    // Poll the ribbon directly. Taking a checkpoint processes pending layout
    // updates and can start another bookmark lookup between assertions.
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QTRY_VERIFY(page->bookmarked);
}

void seedActivity(Fixture &fixture, const QString &previous, const QString &position)
{
    const auto current = fixture.state();
    const auto openKey = BookmarkStore::bookKey(current.value("book").toString(),
                                                current.value("fingerprint").toString().toLatin1());

    struct Book
    {
        const char *key, *title, *author;
        int percent;
        bool finished;
    };

    const Book books[] = {
        { "activity-pride", "Pride and Prejudice", "Jane Austen", 100, true },
        { "activity-moby", "Moby Dick; Or, The Whale", "Herman Melville", 41, false },
        { "activity-war", "War and Peace", "Leo Tolstoy", 22, false },
        { "activity-alice", "Alice's Adventures in Wonderland", "Lewis Carroll", 100, true },
        { "activity-calculus", "Calculus Made Easy", "Silvanus P. Thompson", 18, false },
        { "activity-rivers", "A Map of Quiet Rivers", "Elin Marsh", 38, false },
    };
    const auto identity = [](const char *key) {
        return QStringLiteral("file:///activity/%1.epub").arg(QString::fromLatin1(key));
    };
    // Minutes per day from 3 September. The last twenty days end today.
    const int recent[] = { 45, 30, 62, 18,  0,  88, 185, 0,  24, 51,
                           33, 40, 96, 120, 38, 64, 22,  71, 55, 42 };
    const int earlier[] = { 35, 48, 22, 61, 75, 90, 30, 18, 125, 52, 40, 66, 28 };
    const QDate first(2026, 9, 3);
    const int span = int(first.daysTo(activityToday)) + 1;

    struct Session
    {
        QString book, identity, title, author, start, end;
        qint64 started = 0, milliseconds = 0;
    };

    QMap<QDate, int> days;
    QVector<Session> sessions;
    for (int index = 0; index < span; ++index) {
        const auto date = first.addDays(index);
        const int fromEnd = span - 1 - index;
        int minutes = fromEnd < 20 ? recent[19 - fromEnd] : earlier[index % 13];
        // One gap ends the September streak; a few more break October.
        if (date == QDate(2026, 10, 4) || date == QDate(2026, 10, 9) || date == QDate(2026, 10, 15)
            || date == QDate(2026, 10, 21))
            minutes = 0;
        if (!minutes)
            continue;
        days.insert(date, minutes);
        const auto evening = date < QDate(2026, 9, 29)                     ? 0
                : date < QDate(2026, 10, 12)                               ? 1
                : date >= QDate(2026, 11, 2) && date <= QDate(2026, 11, 7) ? 3
                                                                           : 2;
        const auto morning = date.day() % 2 ? 1 : 4;
        const auto add = [&](int book, int hour, int minute, int length) {
            Session session;
            session.book = QString::fromLatin1(books[book].key);
            session.identity = identity(books[book].key);
            session.title = QString::fromUtf8(books[book].title);
            session.author = QString::fromUtf8(books[book].author);
            session.start = session.end = QStringLiteral("/body/p[1]");
            session.started = QDateTime(date, QTime(hour, minute)).toMSecsSinceEpoch();
            session.milliseconds = qint64(length) * 60000;
            sessions.append(session);
            return &sessions.last();
        };
        const bool openBookDay = date == QDate(2026, 11, 12) || date == activityToday;
        if (minutes >= 60 || openBookDay) {
            const int part = qMin(minutes - 5, qMax(5, minutes * 35 / 100));
            if (openBookDay) {
                auto *session = add(0, 7, 48, part);
                session->book = openKey;
                session->identity = current.value("book").toString();
                // An earlier copy at the same path has its own session key.
                if (date < activityToday)
                    session->book = QStringLiteral("previous-type-tester");
                session->title = QStringLiteral("Trevelyan's Type Tester");
                session->author = QStringLiteral("Aven Teral");
                session->start = previous;
                session->end = date == activityToday ? position : previous;
            } else {
                add(date == QDate(2026, 11, 10)          ? 5
                            : date < QDate(2026, 10, 12) ? evening
                                                         : morning,
                    7, 30, part);
            }
            add(evening, 21, 10, minutes - part);
        } else {
            add(evening, 21, 10, minutes);
        }
    }
    auto write = std::async(std::launch::async, [&] {
        return storage::profileTransaction(fixture.paths.directory, [&](QSqlDatabase &db) {
            QSqlQuery query(db);
            for (auto it = days.cbegin(); it != days.cend(); ++it) {
                query.prepare("INSERT OR REPLACE INTO profile_state(name,format,revision,payload) "
                              "VALUES(?,1,0,?)");
                query.addBindValue("reading-day:" + it.key().toString(Qt::ISODate)
                                   + ":activity-seed");
                query.addBindValue(
                        QString("{\"milliseconds\":%1}").arg(qint64(it.value()) * 60000));
                if (!query.exec())
                    return false;
            }
            int number = 0;
            for (const auto &session : sessions) {
                query.prepare(
                        "INSERT OR REPLACE INTO reading_sessions(id,book,identity,fingerprint,source_key,"
                        "title,author,started,observed,active_ms,start_position,end_position,status) "
                        "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,'completed')");
                for (const QVariant &value :
                     { QVariant(QString("activity-seed-%1").arg(++number)), QVariant(session.book),
                       QVariant(session.identity), QVariant(QString(64, 'a')),
                       QVariant(session.identity), QVariant(session.title),
                       QVariant(session.author), QVariant(session.started),
                       QVariant(session.started + session.milliseconds),
                       QVariant(session.milliseconds), QVariant(session.start),
                       QVariant(session.end) })
                    query.addBindValue(value);
                if (!query.exec())
                    return false;
            }
            for (const auto &book : books) {
                query.prepare("INSERT OR REPLACE INTO book_state(identity,format,revision,payload) "
                              "VALUES(?,1,0,?)");
                query.addBindValue(identity(book.key));
                query.addBindValue(
                        QString("{\"book\":\"%1\",\"percent\":%2,\"finished_position\":\"%3\"}")
                                .arg(identity(book.key))
                                .arg(book.percent)
                                .arg(book.finished ? "/body/p[9]" : ""));
                if (!query.exec())
                    return false;
            }
            for (int word = 0; word < 30; ++word) {
                query.prepare(
                        "INSERT OR REPLACE INTO saved_words(book,word_key,word,identity,fingerprint,"
                        "source_key,title,author,chapter,context,position,dictionary,definition,"
                        "created,looked_up,lookups) VALUES(?,?,?,?,?,?,?,?,'','','','','',?,?,1)");
                const auto name = QString("activity-word-%1").arg(word);
                const qint64 created = QDateTime(activityToday.addDays(-word * 2), QTime(21, 30))
                                               .toMSecsSinceEpoch();
                for (const QVariant &value :
                     { QVariant(QStringLiteral("activity-war")), QVariant(name), QVariant(name),
                       QVariant(identity("activity-war")), QVariant(QString(64, 'a')),
                       QVariant(identity("activity-war")),
                       QVariant(QStringLiteral("War and Peace")),
                       QVariant(QStringLiteral("Leo Tolstoy")), QVariant(created),
                       QVariant(created) })
                    query.addBindValue(value);
                if (!query.exec())
                    return false;
            }
            return true;
        });
    });
    QTRY_VERIFY(write.wait_for(std::chrono::seconds(0)) == std::future_status::ready);
    QVERIFY(write.get());
}

QString labelText(Fixture &fixture, const char *name)
{
    const auto *label = qobject_cast<QLabel *>(fixture.widget(name));
    return label ? label->text() : QString();
}

void openPrologueBody(Fixture &fixture)
{
    if (!fixture.visible("navigationChapters"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter1"));
    QVERIFY(fixture.press("chapter1"));
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    advanceIntoBody(fixture);
}

std::shared_ptr<EngineGate> holdEngine()
{
    auto gate = std::make_shared<EngineGate>();
    qt::invoke(
            engineWorker(),
            [gate] {
                EngineJob activity;
                gate->entered.store(true);
                gate->release.acquire();
            },
            Qt::QueuedConnection);
    return gate;
}

bool revealSettingsOption(Fixture &fixture, const char *name)
{
    auto *reader = fixture.window.readerWindow();
    auto *option = fixture.widget(name);
    if (!reader || !option)
        return false;
    auto *previous = fixture.widget("settingsOptionsPrevious");
    for (int attempt = 0;
         previous && previous->isVisible() && previous->isEnabled() && attempt < 12; ++attempt) {
        if (!fixture.click(previous))
            return false;
        QCoreApplication::processEvents();
    }
    for (int attempt = 0; attempt < 12; ++attempt) {
        auto *hit = reader->childAt(option->mapTo(reader, option->rect().center()));
        if (hit && (hit == option || option->isAncestorOf(hit)))
            return true;
        if (!fixture.press("settingsOptionsNext"))
            return false;
    }
    return false;
}

bool openNitpicks(Fixture &fixture)
{
    return fixture.visible("settingsNitpicksOptions")
            || (revealSettingsOption(fixture, "settingsNitpicks")
                && fixture.press("settingsNitpicks"));
}

bool openTextSizeOption(Fixture &fixture)
{
    if (!fixture.visible("readingMenuSettings")
        && (!fixture.press("readingPage")
            || !QTest::qWaitFor([&] { return fixture.visible("readingMenuSettings"); })))
        return false;
    return fixture.press("readingMenuSettings") && fixture.press("settingsSystem")
            && revealSettingsOption(fixture, "settingsTheming") && fixture.press("settingsTheming")
            && revealSettingsOption(fixture, "settingsThemingTextSize");
}

std::unique_ptr<ui::ModalOverlay> blockOverlayRebuild(QWidget *reader)
{
    auto block = std::make_unique<ui::ModalOverlay>(reader);
    block->setObjectName("testRebuildBlock");
    block->setInputBarrier(false);
    block->setAttribute(Qt::WA_TransparentForMouseEvents);
    block->setGeometry(reader->rect());
    block->show();
    return block;
}

int menuClockPixels(Fixture &fixture)
{
    auto *clock = fixture.widget("menuClock");
    if (!clock)
        return 0;
    clock->ensurePolished();
    return clock->font().pixelSize();
}

bool slightlyLargerTextSaved(Fixture &fixture)
{
    return storage::readJson(fixture.paths.preferences()).value("interface_text_size").toInt()
            == 115;
}

bool chooseTextSize(Fixture &fixture, int percent, const char *row)
{
    if (!fixture.press(row)
        || !QTest::qWaitFor([&] { return fixture.visible("uiTextSizeDialog"); }))
        return false;
    auto *slider = qobject_cast<QSlider *>(fixture.widget("uiTextSizeSlider"));
    if (!slider)
        return false;
    while (slider->value() < percent)
        if (!fixture.press("uiTextSizeLarger"))
            return false;
    while (slider->value() > percent)
        if (!fixture.press("uiTextSizeSmaller"))
            return false;
    return fixture.press("uiTextSizeApply");
}

QString textSizeCaption(Fixture &fixture, const char *row)
{
    auto *button = dynamic_cast<ui::CaptionButton *>(fixture.widget(row));
    return button ? button->caption() : QString();
}

bool revealNitpick(Fixture &fixture, const char *name)
{
    return openNitpicks(fixture) && revealSettingsOption(fixture, name);
}
} // namespace desktop_tests
