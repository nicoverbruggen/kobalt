#include "support/reading_density.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/text.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "assets/font_catalog.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QLabel>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/controls/paged_text.h"
#include "app/reader/navigation/chapter_graph.h"
#include "app/reader/panels/choice_screen.h"
#include "app/reader/navigation/chapter_contents.h"
#include "app/reader/panels/choice.h"
#include <QApplication>
#include <QVariant>
#include <QMouseEvent>
#include <QtMath>
#include <cstdio>
#include "check.h"

void checkChapterContents()
{
    {
        using namespace kobalt;
        QStringList marks;
        ReaderPanelEvents events;
        events.chapterFrame = [&](ChapterFrame frame) {
            marks.append(frame == ChapterFrame::Opening            ? "open"
                                 : frame == ChapterFrame::Painting ? "paint"
                                                                   : "hide");
        };
        events.trace = [&](const char *name, int) { marks.append(QString::fromLatin1(name)); };
        events.measureChapterRows = [] { return true; };
        QWidget host;
        host.resize(1072, 1448);
        host.show();
        ChoiceScreen choices(&host, events);
        choices.resize(host.size());
        choices.showChoices("Book", { { "Chapter", "1", "chapter1" } });
        require(!choices.findChild<QPushButton *>("chapter1Image"),
                "The Chapters list invented an image before the probe finished");
        choices.refreshChapters({ { "Chapter", "target", -1, 0, 0, "map.png" } });
        auto *preview = choices.findChild<QPushButton *>("chapter1Image");
        require(preview && preview->isVisibleTo(&choices),
                "An open Chapters list missed a new preview at the same page");
        const auto image = choices.grab();
        choices.hide();
        const auto beforeMark = [&](const QString &event, const QString &stage) {
            const int index = marks.indexOf(event);
            return index >= 0 && marks.value(index + 1) == stage;
        };
        require(!image.isNull() && beforeMark("open", "chapters-open")
                        && beforeMark("paint", "chapters-paint")
                        && beforeMark("hide", "chapters-hide"),
                "Chapter frame callbacks must run before their trace markers");
        require(marks.contains("rows-state-us") && marks.contains("rows-show-us"),
                "Chapter row tracing omitted its phase totals");
    }
    for (bool dark : { false, true }) {
        QWidget host;
        host.resize(1072, 1448);
        kobalt::ui::WidgetTheme::setDark(&host, dark);
        QPalette palette = host.palette();
        palette.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
        palette.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
        host.setPalette(palette);
        host.show();
        kobalt::ui::styleRoot(&host);
        kobalt::ChapterContents choices(&host);
        choices.resize(host.size());
        QVector<kobalt::Choice> chapters;
        for (int i = 0; i < 35; ++i)
            chapters.append({ QString("Chapter %1").arg(i + 1),
                              QString::number(i),
                              QString("chapter%1").arg(i),
                              {},
                              i == 1 ? 2 : 1,
                              i * 10 });
        chapters[2].value.clear();
        choices.showChapters("Book <title>", chapters, "chapter34");
        QApplication::processEvents();
        auto *contents = &choices;
        auto *previous = choices.findChild<QPushButton *>("contentsPrevious");
        require(choices.currentPage() == 2
                        && choices.findChild<QPushButton *>("contentsNext")->isEnabled(),
                "Contents did not open on the current chapter's page");
        auto *current = contents->findChild<QLabel *>("chapter34Title");
        require(current && !current->font().bold(), "Current chapter uses a bold label");
        require(contents->findChild<QLabel *>("chapter34Number")->text() == "35"
                        && contents->findChild<QLabel *>("chapter34Page")->text() == "341",
                "Current chapter lost its number or start page");
        auto *currentButton = contents->findChild<QPushButton *>("chapter34");
        const auto selectedPaper = currentButton->grab().toImage().pixel(4, 4);
        require(qGray(selectedPaper) == (dark ? 255 : 0), "Current chapter is not filled with ink");
        currentButton->setDown(true);
        QApplication::processEvents();
        require(currentButton->grab().toImage().pixel(4, 4) == selectedPaper,
                "Pressing the current chapter washes out its selected background");
        currentButton->setDown(false);
        previous->click();
        previous->click();
        QApplication::processEvents();
        require(choices.currentPage() == 0 && previous->isEnabled(),
                "Contents pager did not change the visible page");
        contents->findChild<QPushButton *>("chapter0Toggle")->click();
        auto *parent = contents->findChild<QLabel *>("chapter0Title");
        auto *nested = contents->findChild<QLabel *>("chapter1Title");
        require(parent && nested
                        && parent->x()
                                == contents->findChild<QLabel *>("chapter0Number")
                                                ->geometry()
                                                .right()
                                        + 1
                        && nested->x() > parent->x(),
                "Contents lost chapter depth or indented the root level");
        require(contents->findChild<QLabel *>("chapter0Number")->text() == "01",
                "Chapter numbers are not zero-padded");
        require(!contents->findChild<QPushButton *>("chapter2")->isEnabled(),
                "Unresolved chapter remained navigable");
        auto *row = contents->findChild<QPushButton *>("chapter1");
        row->setFocus(Qt::MouseFocusReason);
        row->setDown(true);
        QApplication::processEvents();
        const int highlight = dark ? 51 : 221;
        const auto pressed = row->grab().toImage();
        require(qGray(pressed.pixel(4, 4)) == highlight
                        && qGray(pressed.pixel(nested->x() + 2, 3)) == highlight,
                "Pressed chapter row does not show a full gray highlight");
        for (int x = 1; x < pressed.width() - 1; ++x)
            require(qGray(pressed.pixel(x, 1)) == highlight,
                    "Chapter highlight has an inset focus outline");
        row->setDown(false);
        require(qGray(row->grab().toImage().pixel(4, 4)) == (dark ? 0 : 255),
                "Released chapter row retains a focus highlight");
        row->clearFocus();
        row->setAttribute(Qt::WA_UnderMouse, true);
        QMouseEvent enter(QEvent::MouseMove, QPointF(4, 4), row->mapToGlobal(QPoint(4, 4)),
                          Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(row, &enter);
        require(qGray(row->grab().toImage().pixel(4, 4)) == (dark ? 0 : 255),
                "Chapter row highlights on hover");
        row->setAttribute(Qt::WA_UnderMouse, false);
        QMouseEvent leave(QEvent::MouseMove, QPointF(-1, -1), row->mapToGlobal(QPoint(-1, -1)),
                          Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(row, &leave);
        require(qGray(row->grab().toImage().pixel(4, 4)) == (dark ? 0 : 255),
                "Chapter row retained its highlight after leaving");
        auto *disabled = contents->findChild<QPushButton *>("chapter2");
        disabled->setAttribute(Qt::WA_UnderMouse, true);
        QApplication::sendEvent(disabled, &enter);
        require(qGray(disabled->grab().toImage().pixel(4, 4)) == (dark ? 0 : 255),
                "Unavailable chapter shows a hover highlight");

        QString target;
        choices.selected = [&](const QString &value) { target = value; };
        contents->findChild<QPushButton *>("chapter1")->click();
        require(target == "1", "Contents paging selected a stale destination");
        bool closed = false;
        choices.back = [&] { closed = true; };
        auto *close = choices.findChild<QPushButton *>("contentsClose");
        close->click();
        require(closed, "Contents close did not return to the reader");
        require(close->y() == 0 && close->geometry().right() == close->parentWidget()->width() - 1
                        && close->width() == kobalt::ui::metrics::chrome::cellWidth,
                "The Chapters bar lost its close cell on the right");
        auto *next = choices.findChild<QPushButton *>("contentsNext");
        previous->click();
        require(choices.currentPage() == 2, "Previous did not wrap to the final contents page");
        next->click();
        require(choices.currentPage() == 0, "Next did not wrap to the first contents page");
        previous->click();
        require(contents->findChild<QPushButton *>("chapter34")->grab().toImage().pixel(4, 4)
                        == selectedPaper,
                "Wrapping changed the selected chapter highlight");
        choices.resize(1448, 1072);
        QApplication::processEvents();
        const auto count = choices.findChild<QLabel *>("contentsPage")->text().split(" of ");
        require(count.size() == 2 && count[0].toInt() == choices.currentPage() + 1
                        && count[0].toInt() <= count[1].toInt(),
                "Contents resize left the current page outside its range");
        choices.showChapters("Short book", chapters.mid(0, 3), "chapter0");
        require(!next->isVisibleTo(&choices), "A single page of contents shows a pager");
        choices.showChapters("Empty book", {}, {});
        require(contents->findChild<QLabel *>("contentsEmpty")->isVisible(),
                "Empty contents retained stale chapter rows");
        for (auto *button : contents->findChildren<QPushButton *>())
            require(!button->objectName().startsWith("chapter") || !button->isVisible(),
                    "Empty contents retained a navigable chapter");
    }
    // Checks nested visibility, independent heading actions and source identities after filtering.
    for (bool dark : { false, true }) {
        QWidget host;
        host.resize(1072, 1448);
        kobalt::ui::WidgetTheme::setDark(&host, dark);
        kobalt::ui::styleRoot(&host);
        host.show();
        kobalt::ChapterContents contents(&host);
        contents.resize(host.size());
        const QVector<kobalt::Choice> chapters{
            { "Part A", "part-a", "a", {}, 2, 0 },
            { "Heading", {}, "heading", {}, 4, -1 },
            { "Duplicate", "same", "current", {}, 8, 12 },
            { "Duplicate", "same", "duplicate", {}, 8, 12 },
            { "Other chapter", "other", "other", {}, 4, 20 },
            { "Part B", "part-b", "b", {}, 2, 30 },
            { "Last chapter", "last", "last", {}, 4, 31 },
        };
        auto button = [&](const QString &name) { return contents.findChild<QPushButton *>(name); };
        auto shown = [&](const QString &name) {
            auto *control = button(name);
            return control && control->isVisibleTo(&contents);
        };
        QString selected;
        contents.selected = [&](const QString &value) { selected = value; };
        contents.showChapters("Nested book", chapters, "current");
        require(shown("current") && shown("duplicate") && !shown("last"),
                "Contents did not expand only the current chapter's ancestors");
        require(button("current")->isChecked() && !button("duplicate")->isChecked(),
                "Duplicate destinations confused the current chapter identity");
        require(button("current")->x() == 0 && button("current")->width() == contents.width(),
                "A leaf chapter does not own its full row hit area");
        require(contents.findChild<QLabel *>("currentNumber")->mapTo(&contents, QPoint()).x()
                        == contents.findChild<QLabel *>("aNumber")->mapTo(&contents, QPoint()).x(),
                "Full-width chapter rows shifted the number column");
        const auto chapterImage = contents.grab().toImage();
        const int activeY = button("current")->geometry().center().y();
        require(chapterImage.pixelColor(0, activeY)
                                == contents.palette().color(QPalette::WindowText)
                        && chapterImage.pixelColor(contents.width() - 1, activeY)
                                == contents.palette().color(QPalette::WindowText),
                "The current leaf chapter does not fill its empty disclosure gutter");
        const int separator = button("duplicate")->geometry().bottom();
        require(chapterImage.pixelColor(0, separator) == kobalt::ui::dividerColor(&contents)
                        && chapterImage.pixelColor(contents.width() - 1, separator)
                                == kobalt::ui::dividerColor(&contents),
                "A leaf chapter's separator does not span the whole panel");
        require(!button("heading")->isEnabled() && button("headingToggle")->isEnabled(),
                "A heading without a destination cannot expand its children");
        require(button("headingToggle")->isChecked()
                        && button("headingToggle")->accessibleName().contains("Heading")
                        && !shown("currentToggle"),
                "Disclosure state, label or leaf visibility is wrong");
        require(button("aToggle")->geometry().right() < button("a")->geometry().left(),
                "Disclosure and title hit areas overlap");
        button("aToggle")->click();
        require(!shown("current") && shown("a") && shown("b") && selected.isEmpty(),
                "Collapsing a group navigated or kept descendants visible");
        button("aToggle")->click();
        require(shown("current") && button("headingToggle")->isChecked(),
                "Reopening a group forgot its nested expansion state");
        button("headingToggle")->click();
        require(!shown("current") && shown("other"),
                "Collapsing an unavailable heading hid a sibling");
        button("bToggle")->click();
        require(shown("last") && contents.findChild<QLabel *>("lastNumber")->text() == "07"
                        && contents.findChild<QLabel *>("lastPage")->text() == "32",
                "Filtering changed source numbering or page captions");
        button("last")->click();
        require(selected == "last", "A recycled row selected its old destination");
        button("a")->click();
        require(selected == "part-a", "A parent title toggled instead of navigating");
        contents.resize(720, 700);
        require(shown("aToggle") && !button("headingToggle")->isChecked(),
                "Resize reset chapter expansion");
        contents.showChapters("Nested book", chapters, {}, kobalt::ChapterGroups::All);
        require(shown("current") && button("aToggle")->isChecked()
                        && button("headingToggle")->isChecked(),
                "All chapters left a current-page group collapsed");
        button("contentsNext")->click();
        require(shown("last") && button("bToggle")->isChecked(),
                "All chapters left a later-page group collapsed");
        contents.showChapters("No collapsing", chapters, "current", kobalt::ChapterGroups::Off);
        require(shown("current") && button("a")->x() == 0 && !shown("aToggle")
                        && !shown("headingToggle"),
                "Off retained disclosure controls or collapsed chapters");
        contents.showChapters("Nested book", chapters, {});
        require(!shown("heading") && !shown("last") && contents.currentPage() == 0,
                "Reopening without a current entry retained expansion state");

        QVector<kobalt::Choice> many;
        for (int i = 0; i < 80; ++i)
            many.append({ QString::number(i),
                          QString::number(i),
                          QString("many%1").arg(i),
                          {},
                          i % 2,
                          i });
        contents.showChapters("Paged groups", many, "many79");
        require(shown("many79"), "The current child did not open on its visible page");
        if (!shown("many78Toggle"))
            button("contentsPrevious")->click();
        require(shown("many78Toggle"), "The preceding page lost the current chapter's parent");
        button("many78Toggle")->click();
        require(shown("many78") && !shown("many79"),
                "Last-page collapse lost its parent or left its child visible");
        contents.resize(1448, 1072);
        const auto caption = contents.findChild<QLabel *>("contentsPage")->text().split(" of ");
        require(caption.size() == 2 && caption[0].toInt() <= caption[1].toInt(),
                "Filtered contents resize left an invalid page");
        contents.showChapters("One group", many.mid(0, 2), {});
        require(!shown("contentsNext"), "Collapsed contents retained an unnecessary pager");
        const int twoRows = kobalt::ui::metrics::chrome::actionHeight
                + kobalt::ui::metrics::contents::stripHeight
                + 2 * kobalt::ui::metrics::list::oneLine;
        contents.resize(720, twoRows);
        auto group = many.mid(0, 4);
        group[2].depth = group[3].depth = 1;
        contents.showChapters("Pager threshold", group, {});
        button("many0Toggle")->click();
        require(shown("contentsNext"), "Expanding did not reserve space for the pager");
        button("contentsNext")->click();
        require(contents.currentPage() == 1, "Expanded contents did not page");
        button("contentsPrevious")->click();
        button("many0Toggle")->click();
        require(!shown("contentsNext") && contents.currentPage() == 0,
                "Collapsing did not reclaim the pager space");
        contents.showChapters("Empty", {}, {});
        for (auto *control : contents.findChildren<QPushButton *>())
            require(!control->isVisibleTo(&contents) || !control->objectName().endsWith("Toggle"),
                    "An empty list retained a disclosure button");
        contents.showChapters("Current group", chapters, "a");
        const auto groupImage = contents.grab().toImage();
        const int groupY = button("a")->geometry().center().y();
        require(groupImage.pixelColor(0, groupY) == contents.palette().color(QPalette::Window)
                        && groupImage.pixelColor(contents.width() - 1, groupY)
                                == contents.palette().color(QPalette::WindowText),
                "The current group's highlight covered its separate disclosure cell");
    }
    std::puts(
            "PASS: chapter groups, row highlights, paging and navigation in light and dark themes");
}
