#include "support/reading_density.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include "ui/controls/options/described_option.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkCaptionButton(QApplication &app, const QPalette &originalPalette)
{
    {
        using namespace kobalt::ui;
        QWidget actionHost;
        auto *actions = new QVBoxLayout(&actionHost);
        int clicks = 0;
        auto *action = makeCaptionButton(&actionHost, actions, "typedAction", "Continue",
                                         [&] { ++clicks; });
        require(action->parentWidget() == &actionHost && actions->indexOf(action) == 0
                        && action->focusPolicy() == Qt::NoFocus
                        && action->objectName() == "typedAction"
                        && action->presentation() == CaptionButton::Presentation::ListAction,
                "Action factory loses its layout, ownership, identity or focus policy");
        action->click();
        require(clicks == 1, "Action factory does not connect its callback");
    }
    {
        // A list action with a note centres both lines on their letters: from
        // the label's capitals to the note's baseline, as Restore defaults shows.
        using namespace kobalt::ui;
        QWidget actionHost;
        actionHost.setStyleSheet("background:white;");
        auto *actions = new QVBoxLayout(&actionHost);
        auto *action = makeCaptionButton(&actionHost, actions, "notedAction",
                                         "Restore appearance defaults", [] { });
        action->setCaption("ASKS FIRST");
        action->setChevron(true);
        action->setIconVisible(false);
        action->setFont(interfaceFont(metrics::text::secondary));
        action->setFixedSize(900, metrics::about::actionHeight);
        actionHost.show();
        app.processEvents();
        const auto image = action->grab().toImage();
        const int textRight = image.width() - int(metrics::chrome::actionRight);
        QVector<int> inkRows;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < textRight; ++x)
                if (qGray(image.pixel(x, y)) < 128) {
                    inkRows.append(y);
                    break;
                }
        require(!inkRows.isEmpty(), "List action drew no text");
        // The note is the last group of rows; its baseline is the commonest column bottom.
        int noteTop = inkRows.last();
        for (int i = inkRows.size() - 1; i > 0 && inkRows[i] - inkRows[i - 1] <= 2; --i)
            noteTop = inkRows[i - 1];
        QHash<int, int> bottoms;
        for (int x = 0; x < textRight; ++x)
            for (int y = image.height() - 1; y >= noteTop; --y)
                if (qGray(image.pixel(x, y)) < 128) {
                    ++bottoms[y];
                    break;
                }
        int baseline = noteTop, most = 0;
        for (auto it = bottoms.cbegin(); it != bottoms.cend(); ++it)
            if (it.value() > most) {
                most = it.value();
                baseline = it.key();
            }
        const qreal offset = (inkRows.first() + baseline) / 2.0 - (image.height() - 1) / 2.0;
        require(qAbs(offset) <= 1.5, "List action text is not centred on its letters");
    }
    {
        using namespace kobalt::ui;
        QWidget owner;
        auto *row = makeCaptionButton(&owner, nullptr, "typefacePreview", "Typeface", [] { });
        row->setCaption("SELECTED FACE");
        row->setFixedSize(900, metrics::about::actionHeight);
        owner.show();
        row->show();
        for (bool dark : { false, true }) {
            QPalette colors = originalPalette;
            colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
            colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
            row->setPalette(colors);
            row->setTypefacePreview({});
            app.processEvents();
            const auto plain = row->grab().toImage();
            const QRect preview(row->width() - metrics::chrome::actionRight - px(88), 0, px(88),
                                row->height());
            const auto empty = plain.copy(preview);
            row->setTypefacePreview(interfaceFont().family());
            const auto sans = row->grab().toImage();
            require(sans.copy(preview) != empty, "Typeface row did not draw its Aa preview");
            row->setTypefacePreview(chromeFont().family());
            const auto mono = row->grab().toImage();
            require(mono.copy(preview) != sans.copy(preview),
                    "Typeface row reused the previous face");
            require(mono.copy(0, 0, row->width() - metrics::chrome::actionRight - px(108),
                              row->height())
                            == plain.copy(0, 0,
                                          row->width() - metrics::chrome::actionRight - px(108),
                                          row->height()),
                    "Typeface preview moved the row label or caption");
            row->setTypefacePreview({});
            require(row->grab().toImage() == plain,
                    "Clearing a typeface preview left sample pixels behind");
        }
    }
}
