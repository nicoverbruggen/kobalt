#include "support/strings.h"
#include "support/reading_density.h"
#include "ui/controls/text.h"
#include "ui/dialogs/popup_card.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/popup_window.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include <QLabel>
#include "ui/style/metrics.h"
#include "ui/controls/paged_text.h"
#include "app/reader/navigation/link_panel.h"
#include "app/reader/navigation/website_dialog.h"
#include "hosts/kobo/common/browser_handoff.h"
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScrollBar>
#include <QTextEdit>
#include <QVariant>
#include <QtMath>
#include "check.h"

static void checkAddressSelection(QTextEdit *url, const QString &address)
{
    require(url && url->isReadOnly(), "Website address is missing or editable");
    auto *view = url->viewport();
    url->setFocus();
    const auto before = view->grab().toImage();
    const auto mouse = [&](QEvent::Type type, QPoint point, Qt::MouseButton button,
                           Qt::MouseButtons buttons) {
        QMouseEvent event(type, point, view->mapToGlobal(point), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(view, &event);
    };
    const QPoint start(1, 1), end(view->width() - 2, view->height() - 2);
    mouse(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseMove, end, Qt::NoButton, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, end, Qt::LeftButton, Qt::NoButton);
    require(url->textCursor().selectedText() == address, "Dragging across the address missed text");
    const auto selected = view->grab().toImage();
    QKeyEvent left(QEvent::KeyPress, Qt::Key_Left, Qt::ShiftModifier);
    QApplication::sendEvent(url, &left);
    require(url->textCursor().selectedText() == address.chopped(1),
            "Shift+Left did not shorten the address selection");
    require(selected != before, "Dragging across the address left no visible selection");
    require(view->grab().toImage() != selected, "Address highlight ignored Shift+Left");
}

void checkLinkPanel()
{
    {
        QWidget host;
        host.resize(1072, 1448);
        host.show();
        kobalt::LinkPanel note(&host);
        kobalt::LinkDetails details;
        details.kind = kobalt::LinkKind::Footnote;
        details.target = "passage";
        details.chapter = "Notes:";
        details.html = "<p>Short note.</p>";
        const QRect readingArea(0, 80, 1072, 1288);
        QString destination;
        note.navigate = [&](const QString &target) { destination = target; };
        note.open(details, QRect(80, 100, 150, 40), readingArea);
        QApplication::processEvents();
        auto *text = dynamic_cast<kobalt::ui::PagedText *>(note.findChild<QWidget *>("linkText"));
        auto *open = note.findChild<QPushButton *>("linkOpen");
        auto *next = note.findChild<QPushButton *>("linkNext");
        require(readingArea.contains(note.geometry()), "Lower note overlaps the reading footer");
        require(note.y() > 500 && text->pages() == 1 && !next->isEnabled(),
                "Short note geometry or paging is incorrect");
        require(destination.isEmpty(), "Opening a note navigated without choosing Follow link");
        require(open->text() == kobalt::strings::get("reader.follow_link")
                        && open->accessibleName()
                                == open->text() + " "
                                        + kobalt::strings::get("link_panel.in_chapter")
                                                  .arg("Notes"),
                "Follow link lost the note's chapter");
        auto *resize = note.findChild<QPushButton *>("linkResize");
        auto *close = note.findChild<QPushButton *>("linkClose");
        auto *heading = note.findChild<QLabel *>("linkHeading");
        const auto fitsToolbar = [&] {
            const auto *adjacent = resize->isVisible() ? resize : close;
            return open->isVisible() && !open->icon().isNull()
                    && open->geometry().right() + 1 + kobalt::ui::metrics::chrome::blockTop
                    == adjacent->x()
                    && open->height() < adjacent->height()
                    && qAbs(open->geometry().center().y() - adjacent->geometry().center().y()) <= 1
                    && heading->geometry().right() < open->x()
                    && open->geometry().bottom() < text->y();
        };
        require(fitsToolbar(), "Follow link did not fit beside Close");
        {
            // The lower sheet meets the footer strip at a divider.
            QImage image(note.size(), QImage::Format_ARGB32);
            note.render(&image);
            const QColor edge = QColor::fromRgba(image.pixel(note.width() / 2, note.height() - 1));
            require(edge == kobalt::ui::dividerColor(&note),
                    "The lower sheet lacks its bottom divider");
        }
        open->click();
        require(destination == details.target, "Follow link lost its destination");
        destination.clear();
        note.setCardMode(true, false);
        details.target = "another-passage";
        note.open(details, QRect(80, 100, 150, 40), readingArea);
        require(resize->isVisible() && fitsToolbar(),
                "Compact Follow link did not fit beside Expand");
        open->click();
        require(destination == details.target, "Compact Follow link lost its destination");
        const auto name = open->accessibleName();
        const int narrow = heading->sizeHint().width() + 2 * kobalt::ui::metrics::chrome::inset
                + close->width() + 2 * resize->width() + kobalt::ui::metrics::chrome::blockTop
                + kobalt::ui::px(50);
        note.open(details, QRect(80, 100, 150, 40), QRect(0, 80, narrow, 1288));
        require(resize->isVisible() && fitsToolbar() && open->text().isEmpty()
                        && open->width() == resize->width() && open->accessibleName() == name,
                "Narrow toolbar lost the icon-only action or its accessible label");
        details.target.clear();
        note.open(details, QRect(80, 100, 150, 40), readingArea);
        require(resize->isVisible() && !open->isVisible(),
                "A compact note without a destination kept Follow link");
        note.setCardMode(true, true);
        details.target = "passage";
        details.html =
                QString("<p>A long paragraph with enough text to wrap into several lines at the reader UI size.</p>")
                        .repeated(80);
        note.open(details, QRect(80, 1100, 150, 40), readingArea);
        QApplication::processEvents();
        require(readingArea.contains(note.geometry()), "Upper note overlaps the reading header");
        require(note.y() < 120 && text->pages() > 1 && next->isEnabled(),
                "Long note did not paginate above its reference");
        next->click();
        require(text->page() == 1, "Note Next did not advance");
        require(fitsToolbar() && !open->text().isEmpty(),
                "Follow link did not restore its label on a wider panel");
        note.findChild<QPushButton *>("linkPrevious")->click();
        require(text->page() == 0, "Note Previous did not return");
        details.target.clear();
        details.chapter.clear();
        details.html = "<p>A hidden note.</p>";
        note.open(details, {});
        QApplication::processEvents();
        require(!open->isVisible() && text->page() == 0 && text->pages() == 1,
                "Hidden note retained a target or old pagination");
        host.resize(1480, 720);
        details.target = "passage";
        details.html = "<p>First line.<br/>Second line.</p>";
        note.open(details, QRect(80, 100, 100, 40), host.rect());
        QApplication::processEvents();
        require(text->pages() == 1 && open->isVisible(),
                "A short footnote must fit beside its controls on a landscape phone");
        QWidget browserHost;
        browserHost.resize(1264, 1680);
        browserHost.show();
        kobalt::WebsiteDialog website(&browserHost);
        const QString address = "https://example.org/";
        website.open(address);
        QApplication::processEvents();
        auto *addressView = website.findChild<QTextEdit *>("browserUrl");
        checkAddressSelection(addressView, address);
        auto *confirm = website.findChild<QPushButton *>("linkOpen");
        require(confirm && !confirm->isEnabled(),
                "Unavailable browser did not disable confirmation");
        auto *decline = website.findChild<QPushButton *>("linkNo");
        require(decline && decline->isVisible(), "External website has no No action");
        int browserCalls = 0, dismissals = 0;
        website.browserAvailable = [] { return true; };
        website.openBrowser = [&](const QUrl &url) {
            ++browserCalls;
            return url == QUrl(address);
        };
        website.dismissed = [&] { ++dismissals; };
        website.open(address);
        QApplication::processEvents();
        require(confirm->isEnabled() && browserCalls == 0, "Browser opened before confirmation");
        decline->click();
        require(browserCalls == 0 && dismissals == 1, "No opened the browser");
        confirm->click();
        require(browserCalls == 1 && dismissals == 2, "Yes did not open and dismiss the link");
        const auto savedScale = kobalt::ui::textScale();
        kobalt::ui::setLargeText(1.5);
        {
            kobalt::WebsiteDialog large(&browserHost);
            large.browserAvailable = [] { return true; };
            large.secondaryButton()->setText("Keep reading without opening the browser");
            const auto wrapped = address + QString("chapter").repeated(10);
            large.open(wrapped);
            QApplication::processEvents();
            auto *card = large.card();
            auto *cancel = large.secondaryButton();
            auto *heading = card->findChild<QLabel *>("browserPrompt");
            auto *url = card->findChild<QTextEdit *>("browserUrl");
            checkAddressSelection(url, wrapped);
            require(!url->horizontalScrollBar()->isVisible()
                            && !url->verticalScrollBar()->isVisible(),
                    "A wrapped website address did not fit the dialog");
            require(url->mapTo(card, QPoint()).y() - heading->mapTo(card, QPoint()).y()
                                    - heading->height()
                            == int(kobalt::ui::metrics::notice::headingGap),
                    "Scrollable browser content changed the shared heading gap");
            require(large.primaryButton()->y() < cancel->y(),
                    "Large-text browser prompt did not stack its actions");
            require(cancel->geometry().bottom() == card->height() - 3,
                    "Scrollable browser content displaced the modal footer");
            const auto pixels = card->grab().toImage();
            const auto ink = card->palette().color(QPalette::WindowText);
            require(pixels.pixelColor(0, cancel->geometry().center().y()) == ink
                            && pixels.pixelColor(pixels.width() / 2, pixels.height() - 1) == ink,
                    "Large-text browser prompt lost its footer frame");
        }
        kobalt::ui::setLargeText(savedScale);
        const auto longPath = address + QString("chapter").repeated(200);
        // Repeat the layout with the vertical scrollbar already taking up space.
        for (int pass = 0; pass < 2; ++pass) {
            website.open(longPath);
            QApplication::processEvents();
            require(addressView->verticalScrollBar()->isVisible()
                            && !addressView->horizontalScrollBar()->isVisible(),
                    "The long address should scroll vertically only");
        }
        const auto previousSheet = qApp->styleSheet();
        qApp->setStyleSheet("QLabel { color: black; }");
        {
            kobalt::WebsiteDialog styled(&browserHost);
            styled.open(address);
            QApplication::processEvents();
            auto *label = styled.findChild<QLabel *>("browserUrl");
            require(label && label->isVisible() && label->text() == address
                            && !(label->textInteractionFlags()
                                 & (Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard)),
                    "Host style sheet lost the plain website address");
        }
        qApp->setStyleSheet(previousSheet);
    }
}
