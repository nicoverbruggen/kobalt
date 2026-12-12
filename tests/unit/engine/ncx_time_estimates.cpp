#include "book_fixtures.h"
#include "check.h"
#include "engine/blaze/adapter/engine_document.h"
#include "reader_inputs.h"
#include "reading/word_estimates.h"

#include <QGuiApplication>
#include <QTemporaryDir>

using namespace kobalt;

namespace {
QVector<ReadingEstimates> estimates(const QMap<QString, QByteArray> &files)
{
    QTemporaryDir directory;
    require(directory.isValid() && test::writeBook(directory.path(), "songs.kepub.epub", files),
            "Cannot write test publication");
    QFile file(directory.filePath("songs.kepub.epub"));
    require(file.open(QIODevice::ReadOnly), "Cannot read test publication");
    EngineDocument model(test::readerFonts());
    QString error;
    require(model.open(file.readAll(), QSize(600, 800), { { "koblaze_first_spine_item", -1 } },
                       &error),
            qPrintable(error));
    ReadingActivity activity;
    activity.totalWords = model.wordCounts().total;
    activity.chapters = model.chapterGraph();
    activity.pages = model.pages();
    require(activity.chapters.size() >= 3, "Missing song chapters");

    QVector<ReadingEstimates> samples;
    // Start in front matter, then visit the parent and both nested songs.
    for (int chapter = -1; chapter < 3; ++chapter) {
        if (chapter >= 0)
            require(model.goTo(activity.chapters[chapter].position), "Cannot visit song");
        activity.page = model.page();
        activity.chapter = model.chapterSelection(activity.chapters);
        require(activity.chapter.current == chapter, "Wrong chapter selected");
        samples.append(wordEstimates::readingEstimates(activity, 0.3));
    }
    return samples;
}
} // namespace

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    auto files = test::songbook(3);
    files["songs.xhtml"].replace("<body>", "<body><p>Unlisted front matter.</p>");
    const auto control = estimates(files);
    files["toc.ncx"].replace(
            "</navPoint></navMap>",
            "<navPoint id='missing' playOrder='4'><navLabel><text>Missing</text>"
            "</navLabel><content src='absent.xhtml#top'/></navPoint></navPoint></navMap>");
    const auto broken = estimates(files);
    for (int i = 0; i < control.size(); ++i) {
        require(control[i].chapterMilliseconds > 0 && control[i].bookMilliseconds > 0,
                "Valid control has no estimate");
        require(broken[i].chapterMilliseconds == control[i].chapterMilliseconds
                        && broken[i].bookMilliseconds == control[i].bookMilliseconds,
                qPrintable(QString("Missing NCX target changed estimates at sample %1").arg(i)));
    }
}
