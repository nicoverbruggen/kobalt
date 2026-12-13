#include "support/reading_density.h"
#include "ui/controls/buttons/back_button.h"
#include "ui/controls/text.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/progress_bar.h"
#include "ui/dialogs/popup_card.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/popup_window.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "app/reader/controllers/overlay_manager.h"
#include "app/reader/settings/appearance_preview.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QLabel>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "app/reader/navigation/chapter_contents.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkModalInput()
{
    for (bool dark : { false, true }) {
        namespace metrics = kobalt::ui::metrics;
        QWidget host;
        host.resize(640, 600);
        kobalt::ui::WidgetTheme::setDark(&host, dark);
        auto palette = host.palette();
        palette.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
        palette.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
        host.setPalette(palette);
        kobalt::ui::styleRoot(&host);
        host.show();
        kobalt::ui::ModalOverlay loading(&host);
        loading.card()->message("Applying appearance changes", "updatingText");
        loading.fitCard();
        for (qint64 elapsed : { qint64(0), qint64(999), qint64(1000) }) {
            loading.setDelayedProgress(true, elapsed, 37, "Applying appearance changes...");
            auto *bar = dynamic_cast<kobalt::ui::ProgressBar *>(
                    loading.findChild<QWidget *>("applyingProgress"));
            require(bar && bar->value() == 37, "Loading bar does not use reported progress");
            require(loading.isVisible() == (elapsed >= 1000),
                    "Appearance notice appears before one second or fails to appear afterwards");
            require(!bar->isHidden() == (elapsed >= 1000),
                    "Appearance bar does not follow the one-second threshold");
            require(loading.card()->findChildren<QLabel *>().size() == 1
                            && loading.findChild<QLabel *>("updatingText")->text()
                                    == "Applying appearance changes...",
                    "Relayout notice must contain only its reason label");
            if (elapsed >= 1000)
                require(loading.card()->rect().contains(bar->geometry()),
                        "Loading bar exceeds the modal card");
        }
        for (const auto &message : { "Enabling Bold Reading...", "Disabling Bold Reading...",
                                     "Updating page layout..." }) {
            loading.setDelayedProgress(true, 1100, 0, message);
            require(loading.findChild<QLabel *>("updatingText")->text() == message
                            && loading.card()->findChildren<QLabel *>().size() == 1
                            && dynamic_cast<kobalt::ui::ProgressBar *>(
                                       loading.findChild<QWidget *>("applyingProgress"))
                                            ->value()
                                    == 0,
                    "Replacing a relayout reason adds a second label or retains old progress");
        }
        loading.setDelayedProgress(false, 2500, 100);
        require(!loading.isVisible()
                        && dynamic_cast<kobalt::ui::ProgressBar *>(
                                   loading.findChild<QWidget *>("applyingProgress"))
                                   ->isHidden(),
                "Completed loading notice remains visible");
        loading.setDelayedProgress(true, 0, 0);
        require(!loading.isVisible()
                        && dynamic_cast<kobalt::ui::ProgressBar *>(
                                   loading.findChild<QWidget *>("applyingProgress"))
                                   ->isHidden(),
                "A new render inherits the previous loading notice");
        kobalt::ui::ListRow row(&host);
        row.setTitle("A very long chapter name that must fit in a narrow row");
        require(row.sizeHint().height() == metrics::list::oneLine,
                "One-line row has a different height");
        row.setDetail("A passage from the book");
        require(row.sizeHint().height() == metrics::list::twoLines,
                "Two-line row has a different height");
        row.setCaption("12 MAY 2026");
        require(row.sizeHint().height() == metrics::list::threeLines,
                "Three-line row has a different height");
        auto *remove = row.addAction("remove", "Remove bookmark");
        row.setLeading("01");
        row.setAccessory(kobalt::ui::ListRow::Caption{ "123", 60 });
        row.resize(480, row.sizeHint().height());
        row.show();
        QApplication::processEvents();
        require(row.titleLabel()->text() != row.text()
                        && row.titleLabel()->text().contains(QChar(0x2026)),
                "Row title is not elided");
        require(remove->width() == metrics::chrome::cellWidth && remove->height() == row.height()
                        && remove->geometry().right() == row.width() - 1,
                "Trailing action does not fill its cell");
        require(row.titleLabel()->geometry().right() < row.trailingLabel()->x()
                        && row.trailingLabel()->geometry().right() < remove->x(),
                "Row text overlaps its trailing cell");
        row.setCheckable(true);
        row.setChecked(true);
        QApplication::processEvents();
        require(qGray(row.grab().toImage().pixel(3, 3)) == (dark ? 255 : 0),
                "Current row is not inverted");
        row.setDown(true);
        require(qGray(row.grab().toImage().pixel(3, 3)) == (dark ? 255 : 0),
                "Pressed current row loses its inversion");
        row.setDown(false);
        row.setChecked(false);
        row.setDown(true);
        require(qGray(row.grab().toImage().pixel(3, 3)) == (dark ? 51 : 221),
                "Pressed row has a different highlight");
        row.setDown(false);
        row.setEnabled(false);
        require(qGray(row.grab().toImage().pixel(3, 3)) == (dark ? 0 : 255),
                "Disabled row highlights");
        kobalt::ui::ListHeader header(&host);
        header.resize(480, metrics::list::headerHeight);
        header.setCaptions("Contents · 16 chapters", "Page");
        require(header.leftLabel()->text() == QStringLiteral("Contents · 16 chapters")
                        && header.rightLabel()->text() == "Page"
                        && header.leftLabel()->font().capitalization() == QFont::AllUppercase
                        && header.leftLabel()->geometry().right() < header.rightLabel()->x(),
                "List header loses captions or overlaps columns");
    }
}
