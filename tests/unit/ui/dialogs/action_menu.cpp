#include "support/reading_density.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/action_button.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/dialogs/popup_card.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/popup_window.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QFontInfo>
#include <QLabel>
#include "storage/reader_storage.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "app/reader/dictionaries/dictionary_panel.h"
#include "app/reader/settings/pages/dictionaries_page.h"
#include "app/reader/panels/choice_screen.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkActionMenu(QApplication &app, const QPalette &originalPalette)
{
    for (const bool dark : { false, true }) {
        using namespace kobalt::ui;
        setDensity(designPpi);
        QWidget host;
        kobalt::ui::WidgetTheme::setDark(&host, dark);
        host.resize(1000, 1400);
        QPalette colors = originalPalette;
        const QColor paper = dark ? Qt::black : Qt::white, ink = dark ? Qt::white : Qt::black;
        colors.setColor(QPalette::Window, paper);
        colors.setColor(QPalette::WindowText, ink);
        host.setPalette(colors);
        styleRoot(&host);
        host.show();
        {
            // An action menu: header parts are optional, and a choice closes the menu first.
            QStringList calls;
            QImage cover(60, 90, QImage::Format_RGB32);
            cover.fill(Qt::darkBlue);
            ActionMenu menu(&host, { cover, "A book", "An author", "42% · 1 MB" },
                            { actionItem("Open", "open", ControlIcon::Dictionary,
                                         [&calls] { calls.append("open"); }),
                              { "Without icon", "plain", false, ControlIcon::More, {} } });
            menu.dismissed = [&calls] { calls.append("dismissed"); };
            menu.show();
            app.processEvents();
            require(menu.actions().size() == 2 && menu.action("open") && menu.action("plain")
                            && !menu.action("x"),
                    "Action menu rows are missing");
            auto *header = menu.findChild<QWidget *>("actionMenuHeader");
            require(header && header->accessibleName() == "A book An author 42% · 1 MB",
                    "Action menu header is incomplete");
            // The header is as tall as its thumbnail plus margins, without spare space.
            const auto margins = QMargins(metrics::notice::cardMargins);
            require(header->height()
                            == margins.top() + metrics::actionMenu::thumbnailHeight
                                    + margins.bottom(),
                    "Action menu header has spare height");
            require(menu.action("open")->width() >= menu.card()->width() - 4,
                    "Action menu rows do not span the card");
            const auto original = host.size();
            host.resize(600, host.height());
            app.processEvents();
            require(menu.card()->width() == host.width() - 2 * metrics::notice::sideClearance,
                    "Action menu did not refit after the window narrowed");
            host.resize(original);
            app.processEvents();
            menu.action("open")->click();
            require(calls == QStringList({ "dismissed", "open" }),
                    "Choosing an action did not close the menu first");
            ActionMenu plain(&host, {}, { { "Only", "only", false, ControlIcon::More, {} } });
            require(!plain.findChild<QWidget *>("actionMenuHeader"), "An empty header was shown");
        }
        {
            // A row measured before polishing used the application font, not
            // its style sheet font. On Kobo, Nickel's application font made
            // option rows too short and clipped the card around them.
            // The bundled monospace font wraps differently from the application font.
            const auto styled = QFontInfo(kobalt::ui::chromeFont()).family();
            require(styled != QApplication::font().family(),
                    "Option font check needs a font other than the application font");
            QWidget parent;
            parent.setStyleSheet(QString("*{font-family:\"%1\";}").arg(styled));
            const QString description =
                    "A description that is long enough to wrap onto several lines.";
            auto *reference = new DescribedOption("Option", description, &parent);
            reference->ensurePolished();
            require(reference->font().family() == styled,
                    "Option did not take its font from the style sheet");
            auto *early = new DescribedOption("Option", description, &parent);
            require(early->heightForWidth(320) == reference->heightForWidth(320),
                    "Option was measured with the application font before polishing");
        }
        {
            struct Action final : ActionButton
            {
                using ActionButton::ActionButton;
                int changes = 0;

                bool event(QEvent *event) override
                {
                    if (event->type() == WidgetTraits::changeEventType())
                        ++changes;
                    return ActionButton::event(event);
                }
            } action(&host);

            action.setPrimaryAction(false);
            action.setInvertsOnPress(false);
            action.setModalLeftRule(false);
            require(action.changes == 3, "Initial false action traits must notify independently");
            action.setPrimaryAction(false);
            action.setInvertsOnPress(false);
            action.setModalLeftRule(false);
            require(action.changes == 3, "Unchanged action traits notified twice");
        }
        ChoiceModal choice(&host, { "A required description", "A title", {} },
                           { "Cancel", "cancel" }, { "Continue", "continue" });
        choice.card()->fitToWidth(760);
        choice.show();
        app.processEvents();
        require(choice.primaryButton()->y() == choice.secondaryButton()->y(),
                "Short modal actions were not side by side");
        require(choice.secondaryButton()->x() < choice.primaryButton()->x(),
                "Secondary modal action was not on the left");
        require(WidgetTraits::isPrimaryAction(choice.primaryButton())
                        && !WidgetTraits::isPrimaryAction(choice.secondaryButton()),
                "Modal action appearances were reversed");
        require(WidgetTraits::hasModalLeftRule(choice.primaryButton())
                        && !WidgetTraits::hasModalLeftRule(choice.secondaryButton()),
                "The divider belongs on the right action only");
        for (auto *button : { choice.primaryButton(), choice.secondaryButton() }) {
            const auto fill = paper;
            const auto hasLabel = [](const QImage &image, const QColor &background) {
                int inkPixels = 0;
                for (int y = 10; y < image.height() - 10; ++y)
                    for (int x = 10; x < image.width() - 10; ++x)
                        if (QColor::fromRgba(image.pixel(x, y)) != background)
                            ++inkPixels;
                return inkPixels > 20;
            };
            const auto normal = button->grab().toImage();
            require(QColor::fromRgba(normal.pixel(5, 5)) == fill,
                    "Modal action has the wrong background");
            require(hasLabel(normal, fill), "Modal action label disappeared into its background");
            button->setDown(true);
            app.processEvents();
            require(QColor::fromRgba(button->grab().toImage().pixel(5, 5))
                            == QColor(dark ? "#333333" : "#dddddd"),
                    "Pressed modal action has the wrong background");
            require(hasLabel(button->grab().toImage(), QColor(dark ? "#333333" : "#dddddd")),
                    "Pressed modal action label disappeared");
            button->setDown(false);
            button->setEnabled(false);
            app.processEvents();
            require(hasLabel(button->grab().toImage(), paper),
                    "Disabled modal action label disappeared");
            button->setEnabled(true);
        }
        // Async descriptions must resize nested headings after the initial short message.
        choice.descriptionLabel()->setText(
                "On this device · 12.3%\nLocal chapter\n\nSynced position · 45.6%\nRemote "
                "chapter\nDevice: Test reader\nSynced: 8 Nov 2026 09:00\n\nThe synced position "
                "is ahead.");
        choice.fitCard();
        app.processEvents();
        auto *body = choice.descriptionLabel();
        require(body->height() >= body->heightForWidth(body->width()),
                "Updated modal description is clipped inside its heading");
        const int expandedHeight = choice.card()->height();
        body->setText("A short result");
        choice.fitCard();
        app.processEvents();
        require(choice.card()->height() < expandedHeight
                        && body->height() >= body->heightForWidth(body->width()),
                "Updated modal kept the previous description's height");
        choice.primaryButton()->setText("Use this font as my default for all books");
        choice.card()->fitToWidth(400);
        app.processEvents();
        require(choice.primaryButton()->y() < choice.secondaryButton()->y(),
                "Long modal actions were not stacked");
        require(!WidgetTraits::hasModalLeftRule(choice.primaryButton())
                        && !WidgetTraits::hasModalLeftRule(choice.secondaryButton()),
                "Stacked modal actions kept a vertical divider");
        require(choice.primaryButton()->height() >= choice.secondaryButton()->height(),
                "Long modal action lost its wrapping space");
        require(choice.card()->rect().contains(choice.primaryButton()->geometry()),
                "Modal action escaped its card");
        choice.primaryButton()->setText("Yes");
        choice.card()->fitToWidth(760);
        app.processEvents();
        require(choice.primaryButton()->y() == choice.secondaryButton()->y(),
                "Modal actions did not return to one row");
        require(WidgetTraits::hasModalLeftRule(choice.primaryButton()),
                "Side-by-side modal actions lost their divider after stacking");
        {
            PopupCard resizing(&host);
            auto *body = resizing.message(
                    "This description wraps at a narrow width and must shrink when the card grows wider.",
                    "resizingDescription");
            resizing.fitToWidth(400);
            const int narrowHeight = body->height();
            resizing.fitToWidth(760);
            require(body->height() < narrowHeight,
                    "Modal description kept its narrow wrapping after widening");
            setTreeLook(body, looks::font(48));
            resizing.fitToWidth(760);
            const int largeHeight = body->height();
            setTreeLook(body, looks::font(24));
            resizing.fitToWidth(760);
            require(body->height() < largeHeight,
                    "Modal description kept its previous font height");
        }
        QImage image(320, 120, QImage::Format_RGB32);
        image.fill(Qt::green);
        NoticeModal notice(&host, { {}, "Title without a body", image }, { "OK", "ok" });
        notice.card()->fitToWidth(400);
        notice.show();
        app.processEvents();
        require(notice.card()->findChildren<QLabel *>().size() == 2,
                "Optional body left an empty label");
        require(!notice.descriptionLabel(), "Notice without a body created a description");
        require(choice.descriptionLabel()->textFormat() == Qt::PlainText,
                "Modal description interpreted markup");
        require(notice.card()->findChildren<QPushButton *>().size() == 1,
                "Notice did not have exactly one action");
        require(!notice.card()->grab().isNull(), "Modal with an image could not be painted");
        host.resize(380, 1000);
        app.processEvents();
        require(choice.card()->width() <= host.width() - 2 * int(metrics::notice::sideClearance),
                "Modal ignored the screen side clearance");
        require(choice.rect().contains(choice.card()->geometry()),
                "Resized modal card escaped its screen");
    }
    {
        // Export destinations include the full path, including long profile paths.
        kobalt::ui::setDensity(kobalt::ui::designPpi);
        kobalt::ui::setLargeText(1.5);
        QWidget landscape;
        landscape.resize(1448, 1072);
        const QString description =
                "Export all annotations from Trevelyan's Type Tester as a compressed HTML file? "
                "Unarchive the ZIP to open the HTML file.\n\nSave to /"
                + QString("a-long-worktree-directory/").repeated(12) + "annotations/book-html.zip.";
        kobalt::ui::ChoiceModal confirmation(&landscape, { description, "Export annotations?", {} },
                                             { "Cancel", "cancel" }, { "Export", "export" });
        confirmation.card()->fitToWidth(760);
        landscape.show();
        confirmation.show();
        app.processEvents();
        require(landscape.rect().contains(confirmation.card()->geometry()),
                "A long export destination pushed the large-text landscape dialog outside the screen");
        kobalt::ui::setLargeText(1);
    }
    kobalt::ui::setDensity(kobalt::ui::designPpi);
}
