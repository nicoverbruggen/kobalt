#include "app/library/book_pages.h"
#include "library/library_index.h"
#include <QImage>
#include <QPainter>
#include <QPushButton>
#include "ui/controls/widget_traits.h"
#include "ui/controls/text.h"
#include "assets/font_catalog.h"
#include "support/percentage_text.h"
#include "support/strings.h"
#include "ui/style/metrics.h"
#include <QLabel>
#include "hosts/kobo/display/keyboard_refresh.h"
#include "app/library/library_view.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

// A long title on a cover without an image ends on a whole line.
static void checkPlainCoverTitle()
{
    using namespace kobalt;
    library::Book book;
    book.title = QString("An exceedingly long title about the borrowed lighthouse ").repeated(8);
    for (const int width : { 180, 260, 300, 400 }) {
        QImage image(width, width * 3 / 2, QImage::Format_RGB32);
        QPainter painter(&image);
        library::BookPages::paintPlainCover(painter, image.rect(), book, Qt::black, Qt::white);
        painter.end();
        // The last row of the title area, just above the lower rule.
        const int inset = qMax(4, width / 12);
        const int bottom = image.rect().bottom() - image.height() / 5 - (inset - inset / 2) - 1;
        for (int x = inset; x < width - inset; ++x)
            require(qGray(image.pixel(x, bottom)) > 200, "A long cover title is cut in a line");
    }
}

void checkLibraryView(QApplication &app)
{
    checkPlainCoverTitle();
    {
        using namespace kobalt;
        library::Index index;
        library::LibraryView view(index, {});
        // Twelve covers fit without the pager, eight once it appears.
        view.resize(ui::px(1072), ui::px(1360));
        view.show();
        app.processEvents();
        for (int i = 0; i < 20; ++i) {
            library::Book book;
            book.key = QString::number(i);
            index.books.insert(book.key, book);
        }
        view.refresh();
        auto *browse = view.findChild<QPushButton *>("libraryBrowseAll");
        require(browse && !browse->isVisible(), "Cover grid offers to browse itself");
        index.settings.view = library::View::Home;
        index.settings.hideFinished = true;
        view.refresh();
        require(browse->isVisible() && browse->text() == "Browse all 20 books",
                "Empty Home shelf does not offer the collection");
        view.settingsChanged = [&](const library::Settings &settings) {
            index.settings = settings;
            view.refresh();
        };
        browse->click();
        require(index.settings.view == library::View::Grid && !index.settings.hideFinished,
                "Browse all did not show all books");
        auto *counter = view.findChild<QLabel *>("libraryPage");
        const auto count = strings::get("navigation.page_count");
        require(counter && counter->isVisible() && counter->text() == count.arg(1).arg(3),
                "The first grid refresh counted rows behind the pager");
        view.pageButton(-1);
        require(counter->text() == count.arg(3).arg(3),
                "Turning back from the first grid page skipped the last page");
        while (index.books.size() > 10)
            index.books.erase(index.books.begin());
        view.refresh();
        require(!counter->isVisible(), "A smaller grid kept the old pager's space");
    }
    {
        kobalt::library::Index index;
        for (int i = 0; i < 30; ++i)
            index.folders.append(
                    { QString("/books/folder-%1").arg(i), QString("Folder %1").arg(i) });
        for (int i = 0; i < 30; ++i) {
            kobalt::library::Book book;
            book.key = QString::number(i);
            book.title = QString("Book %1").arg(i);
            book.opened = 1;
            book.percent = 20;
            index.books.insert(book.key, book);
        }
        kobalt::library::LibraryView library(index, [](const QString &) { return QString(); });
        library.resize(1072, 1448);
        library.show();
        for (auto view : { kobalt::library::View::Home, kobalt::library::View::List,
                           kobalt::library::View::Grid }) {
            index.settings.view = view;
            library.refresh();
            app.processEvents();
            auto *counter = library.findChild<QLabel *>("libraryPage");
            require(counter && counter->isVisible(), "Multi-page Library view has no pager");
            const auto first = counter->text();
            library.pageButton(1);
            require(counter->text() != first, "Hardware buttons did not advance a Library view");
            library.pageButton(-1);
            require(counter->text() == first, "Hardware buttons did not return a Library view");
        }
        for (const QSize size : { QSize(1072, 1448), QSize(1448, 700) }) {
            library.resize(size);
            library.show();
            library.refresh();
            library.findChild<QPushButton *>("libraryMore")->click();
            library.findChild<QPushButton *>("libraryMoreFolders")->click();
            app.processEvents();
            auto *counter = library.findChild<QLabel *>("libraryFoldersPage");
            auto *folderPage = library.findChild<QWidget *>("libraryFolders");
            require(counter && counter->isVisible(), "Long folder list has no pager");
            const auto first = counter->text();
            QSet<QString> reached;
            int turns = 0;
            do {
                for (auto *widget : folderPage->findChildren<QWidget *>()) {
                    const auto name = widget->objectName();
                    if (!name.startsWith("libraryFolder") && name != "libraryCheckAtStart")
                        continue;
                    const auto center = widget->mapTo(&library, widget->rect().center());
                    auto *hit = library.childAt(center);
                    if (hit == widget || (hit && widget->isAncestorOf(hit)))
                        reached.insert(name);
                }
                library.pageButton(1);
                require(++turns < 100, "Folder paging did not wrap");
            } while (counter->text() != first);
            require(turns > 1, "Long folder list stayed on one page");
            for (int i = 0; i < index.folders.size(); ++i)
                require(reached.contains(QString("libraryFolder%1").arg(i)),
                        "Folder paging lost a row");
            require(reached.contains("libraryCheckAtStart") && reached.contains("libraryFoldersAdd")
                            && reached.contains("libraryFoldersRescan"),
                    "Folder paging lost the controls after the list");
            library.pageButton(-1);
            require(counter->text() != first, "Folder paging did not wrap backwards");
            library.pageButton(1);
            require(counter->text() == first, "Folder paging did not return to its first page");
            library.dismiss();
        }
    }
}
