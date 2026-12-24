// Opens every page of tests/fixtures/mixed-writing as a book of its own. Each one mixes
// horizontal and vertical writing. The checks need no reference images: every letter of the
// page must be drawn once inside the paper, clear of the other words, and a tap must find it.
#include "reader_inputs.h"
#include "check.h"
#include "epub_fixture.h"
#include "engine/blaze/adapter/engine_document.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonObject>
#include <QXmlStreamReader>
#include <algorithm>
#include <cstdio>

using namespace kobalt;

namespace {
const QSize portrait(600, 800);
const QSize spread(1200, 800);

QByteArray readFile(const QString &path)
{
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), qPrintable("Cannot open " + path));
    return file.readAll();
}

using Letters = QMap<QChar, int>;

void count(Letters &letters, const QString &text)
{
    for (const QChar c : text)
        if (c.isLetterOrNumber())
            ++letters[c];
}

// The letters of the page body. Ruby text beside the first line of a page has no tap target.
Letters lettersOf(const QString &name, const QByteArray &page)
{
    Letters letters;
    QXmlStreamReader xml(page);
    int skipped = 0;
    while (!xml.atEnd()) {
        xml.readNext();
        const bool hidden =
                xml.name() == QLatin1String("head") || xml.name() == QLatin1String("rt");
        if (xml.isStartElement() && hidden)
            ++skipped;
        else if (xml.isEndElement() && hidden)
            --skipped;
        else if (xml.isCharacters() && !skipped)
            count(letters, xml.text().toString());
    }
    require(!xml.hasError(), qPrintable(name + ": " + xml.errorString()));
    require(!letters.isEmpty(), qPrintable(name + " has no text to check"));
    return letters;
}

struct Word
{
    QString text;
    QVector<QRect> places;
};

// All words that taps find on the open page, by their position in the book.
QMap<QString, Word> wordsOnPage(EngineDocument &reader, const QSize &paper, QStringList &faults)
{
    constexpr int step = 8;
    QMap<QString, Word> words;
    for (int y = step / 2; y < paper.height(); y += step)
        for (int x = step / 2; x < paper.width(); x += step) {
            const auto word = reader.wordAt({ x, y });
            if (word.text.isEmpty())
                continue;
            const QVector<QRect> places(word.rectangles.begin(), word.rectangles.end());
            const bool near = std::any_of(places.begin(), places.end(), [&](const QRect &place) {
                return place.adjusted(-6, -6, 6, 6).contains(x, y);
            });
            if (!near)
                faults += QString("a tap at %1,%2 finds %3 elsewhere").arg(x).arg(y).arg(word.text);
            words.insert(word.start, { word.text, places });
        }
    return words;
}

bool overlaps(const Word &a, const Word &b)
{
    for (const auto &first : a.places)
        for (const auto &second : b.places) {
            const auto shared = first.intersected(second);
            // Line boxes may touch. Text covers other text when a third is shared both ways.
            if (3 * shared.width() > qMin(first.width(), second.width())
                && 3 * shared.height() > qMin(first.height(), second.height()))
                return true;
        }
    return false;
}

QStringList check(const QString &name, const test::BookFiles &files, const Letters &expected,
                  int columns)
{
    QString error;
    QStringList faults;
    const QSize paper = columns == 2 ? spread : portrait;
    EngineDocument reader(test::readerFonts());
    require(reader.openResources(test::memoryResources(files), test::resourceSizes(files), paper,
                                 { { "columns", columns } }, &error),
            qPrintable(name + ": " + error));
    QMap<QString, QString> found;
    for (int page = 0; page < reader.pages(); ++page) {
        reader.go(page);
        reader.goTo(reader.position());
        if (reader.page() != page)
            faults += QString("the position of page %1 opens another page").arg(page + 1);
        reader.go(page);
        const auto words = wordsOnPage(reader, paper, faults);
        for (auto it = words.cbegin(); it != words.cend(); ++it) {
            found.insert(it.key(), it->text);
            for (const auto &place : it->places)
                if (!QRect({}, paper).contains(place))
                    faults += it->text + " is cut off by the paper";
            for (auto other = std::next(it); other != words.cend(); ++other)
                // Ruby text uses the space between two lines.
                if (!it.key().contains("/ruby") && !other.key().contains("/ruby")
                    && overlaps(*it, *other))
                    faults += it->text + " and " + other->text + " overlap";
            reader.goTo(it.key());
            if (reader.page() != page)
                faults += it->text + " opens another page";
            reader.go(page);
        }
    }
    Letters drawn;
    for (const auto &text : std::as_const(found))
        count(drawn, text);
    for (auto it = expected.cbegin(); it != expected.cend(); ++it)
        if (drawn.value(it.key()) < it.value())
            faults += QString("%1 of %2 %3 missing")
                              .arg(it.value() - drawn.value(it.key()))
                              .arg(it.value())
                              .arg(it.key());
    return faults;
}

// A single page uses the same style sheets and images as a whole folder run.
int checkPages(const QFileInfo &input)
{
    const QDir directory = input.isDir() ? QDir(input.filePath()) : input.dir();
    test::BookFiles resources;
    for (const auto &file : directory.entryList({ "*.css", "*.png", "*.svg" }, QDir::Files))
        resources[file] = readFile(directory.filePath(file));
    const auto pages = input.isDir() ? directory.entryList({ "*.xhtml" }, QDir::Files, QDir::Name)
                                     : QStringList{ input.fileName() };
    require(!pages.isEmpty(), qPrintable("No pages in " + directory.path()));
    int failures = 0;
    for (const auto &page : pages) {
        const auto name = directory.dirName() + '/' + page;
        auto files = resources;
        files[page] = readFile(directory.filePath(page));
        const auto expected = lettersOf(name, files[page]);
        files = test::epub(files);
        // As a whole book and one chapter at a time.
        for (const int chapters : { 0, 1 }) {
            setChapterModeOverride(chapters);
            // A row taller than a page can also break at the end of a second column.
            for (const int columns : { 1, 2 }) {
                if (columns == 2 && !page.contains("tall-row"))
                    continue;
                const auto faults = check(name, files, expected, columns);
                if (faults.isEmpty())
                    continue;
                ++failures;
                std::fprintf(stderr, "FAIL %s (%s, columns: %d): %s\n", qPrintable(name),
                             chapters ? "chapter" : "whole book", columns,
                             qPrintable(faults.mid(0, 5).join("; ")));
            }
        }
    }
    return failures;
}
} // namespace

// CTest passes one page. A manual run can also check whole folders.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    const QString fixtures = QStringLiteral(KOBALT_TEST_FIXTURES) + "/mixed-writing/";
    QStringList inputs = app.arguments().mid(1);
    if (inputs.isEmpty())
        inputs = QStringList{ fixtures + "book", fixtures + "cases",
                              fixtures + "web-platform-tests" };
    int failures = 0;
    for (const auto &input : std::as_const(inputs))
        failures += checkPages(QFileInfo(input));
    require(!failures, "A page that mixes writing directions lost or misplaced text");
    return 0;
}
