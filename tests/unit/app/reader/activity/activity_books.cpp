#include "app/reader/activity/pages/activity_books.h"
#include "ui/style/theme.h"
#include <QApplication>
#include <QImage>
#include <QPushButton>
#include "check.h"

// Book copies shortens a long file name, not the date that tells two copies apart.
void checkActivityCopies()
{
    using namespace kobalt;
    QWidget host;
    ui::styleRoot(&host);
    host.resize(700, 1000);
    ActivityBooks page(&host, "copies", "copy", false);
    page.resize(host.size());
    host.show();
    const auto draw = [&page](const QString &date) {
        activity::BookTotal copy;
        copy.book = "copy";
        copy.title = "Title";
        copy.milliseconds = 60000;
        copy.sessions = 1;
        page.reset();
        page.showCopySource = true;
        page.copyCaptions.insert(copy.book, "1 · " + QString("a-long-file-name-").repeated(6));
        page.copyDates.insert(copy.book, date);
        page.setGroups({ { QDate(2026, 11, 1), copy.milliseconds, { copy }, {} } }, 0);
        QApplication::processEvents();
        auto *row = page.findChild<QPushButton *>("copy1");
        require(row && row->isVisible(), "The copy has no row");
        return row->grab().toImage();
    };
    require(draw(" · 14 Nov 2026") != draw(" · 14 Nov 2025"),
            "A long file name cut the date of a book copy");
}
