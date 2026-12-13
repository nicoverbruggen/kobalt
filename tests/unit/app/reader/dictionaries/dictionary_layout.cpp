#include "platform/api/keyboard_state.h"
#include "support/reading_density.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/icons.h"
#include "ui/controls/labels/whole_line_label.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/text.h"
#include "ui/controls/progress_bar.h"
#include "ui/dialogs/popup_card.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "app/reader/settings/appearance_preview.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QLabel>
#include <QLineEdit>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/controls/paged_text.h"
#include "app/reader/dictionaries/dictionary_panel.h"
#include "app/reader/settings/pages/dictionaries_page.h"
#include "hosts/kobo/display/keyboard_refresh.h"
#include <QApplication>
#include <QVariant>
#include <QPainter>
#include <QtMath>
#include <QKeyEvent>
#include "check.h"

void checkDictionaryLayout(QApplication &app, QWidget &reader)
{
    {
        kobalt::ui::PagedText text(&reader);
        text.resize(300, 260);
        text.setMargins({});
        text.setTextFont(kobalt::ui::interfaceFont(30));
        text.show();
        const auto lineGap = [&text] {
            const auto image = text.grab().toImage().convertToFormat(QImage::Format_RGB32);
            QVector<int> starts;
            bool previousInk = false;
            for (int y = 0; y < image.height(); ++y) {
                bool ink = false;
                for (int x = 0; x < image.width(); ++x)
                    ink |= qGray(image.pixel(x, y)) < 80;
                if (ink && !previousInk)
                    starts.append(y);
                previousInk = ink;
            }
            require(starts.size() == 3, "Dictionary line spacing clipped or overlapped a line");
            return starts[1] - starts[0];
        };
        text.setMinimumLineHeight(100);
        text.setHtml("<p style='line-height:8px'>Hg<br>Hg<br>Hg</p>");
        const int standard = lineGap();
        text.setMinimumLineHeight(120);
        require(lineGap() > standard, "Dictionary leading did not increase with the larger size");
        text.setHtml("<p style='line-height:150%'>Hg<br>Hg<br>Hg</p>");
        const int roomy = lineGap();
        text.setMinimumLineHeight(110);
        require(lineGap() == roomy, "Automatic dictionary leading reduced existing wider spacing");
        text.setHtml("<p style='line-height:100%'>Hg<br>Hg<br>Hg</p>");
        text.setMinimumLineHeight(120);
        text.setMinimumLineHeight(0);
        require(lineGap() == standard, "Restoring the dictionary size kept added line spacing");
        text.setMinimumLineHeight(120);
        const int beforeFontChange = lineGap();
        QEvent fontChange(QEvent::FontChange);
        QApplication::sendEvent(&text, &fontChange);
        require(lineGap() == beforeFontChange, "A font refresh discarded dictionary line spacing");
    }
    {
        kobalt::DictionaryPanel panel(&reader);
        auto *definition = dynamic_cast<kobalt::ui::PagedText *>(
                panel.findChild<QWidget *>("dictionaryDefinition"));
        require(definition, "Dictionary definition widget is missing");
        const auto body = kobalt::ui::brandFont(30).family();
        const auto otherBody = kobalt::ui::chromeFont(30).family();
        const auto overrideFamily = kobalt::ui::interfaceFont(30).family();
        panel.setBookFont(body);
        panel.setDefinitionFont({}, 120);
        require(definition->textFont().family() == body,
                "Default dictionary font did not follow the book body");
        panel.setBookFont(otherBody);
        require(definition->textFont().family() == otherBody,
                "Default dictionary font did not follow a changed book font");
        panel.setDefinitionFont(overrideFamily, 140);
        const auto overrideSize = definition->textFont().pixelSize();
        panel.setBookFont(body);
        require(definition->textFont().family() == overrideFamily
                        && definition->textFont().pixelSize() == overrideSize,
                "Changing the book font replaced the explicit dictionary override");
        panel.setDefinitionFont({}, 140);
        require(definition->textFont().family() == body
                        && definition->textFont().pixelSize() == overrideSize,
                "Resetting the dictionary face did not restore the book font at the selected dictionary size");
    }
    for (const bool dark : { false, true }) {
        QWidget host;
        host.resize(600, 800);
        kobalt::ui::WidgetTheme::setDark(&host, dark);
        host.setPalette(kobalt::ui::readerPalette(host.palette(), dark));
        host.show();
        kobalt::DictionaryPanel panel(&host);
        kobalt::DictionaryResult contrast;
        contrast.received = true;
        contrast.dictionary = "Contrast fixture";
        const QColor foreground = dark ? Qt::black : Qt::white;
        const QColor background = dark ? Qt::white : Qt::black;
        contrast.html = QString("<p><span style='color:%1;background-color:%2'>MMMM</span></p>")
                                .arg(foreground.name(), background.name());
        panel.open("word", contrast, QRect(10, 10, 40, 40));
        app.processEvents();
        auto *definition = panel.findChild<QWidget *>("dictionaryDefinition");
        require(definition && definition->isVisible(),
                "Contrast fixture did not open a dictionary definition");
        const auto image = definition->grab().toImage().convertToFormat(QImage::Format_RGB32);
        const auto capture = qEnvironmentVariable("KOBALT_RICH_TEXT_CAPTURE");
        if (!capture.isEmpty())
            require(image.save(capture
                               + QString("/dictionary-%1.png").arg(dark ? "dark" : "light")),
                    "Cannot save dictionary contrast capture");
        QRect backdrop;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (image.pixelColor(x, y) == background)
                    backdrop |= QRect(x, y, 1, 1);
        require(backdrop.width() > 30 && backdrop.height() > 20,
                "Dictionary definition lost its explicit background");
        int ink = 0;
        for (int y = backdrop.top(); y <= backdrop.bottom(); ++y)
            for (int x = backdrop.left(); x <= backdrop.right(); ++x)
                ink += image.pixelColor(x, y) == foreground;
        require(ink > 100, "Dictionary definition text is invisible against its background");
        contrast.dictionaryId = "downloaded:en-en";
        contrast.html = "<div><span style=\"color:#666666\">1.</span> Main text"
                        "<br/><i style=\"color:#666666\">Example sentence</i></div>";
        panel.open("word", contrast, QRect(10, 10, 40, 40));
        app.processEvents();
        const auto downloaded = definition->grab().toImage();
        const QColor secondary(dark ? "#bbbbbb" : "#444444");
        int secondaryPixels = 0;
        for (int y = 0; y < downloaded.height(); ++y)
            for (int x = 0; x < downloaded.width(); ++x)
                secondaryPixels += downloaded.pixelColor(x, y) == secondary;
        require(secondaryPixels > 20, "Downloaded examples must contrast with the paper");
    }
    {
        const QRect keyboard(0, 900, 1072, 548), key(927, 1235, 95, 95), query(0, 0, 595, 112);
        require(kobalt::keyboardEditDamage(QRegion(key) + query, keyboard, query)
                        && kobalt::keyboardEditDamage(key, keyboard, query)
                        && kobalt::keyboardEditDamage(query, keyboard, query),
                "Key and field edits must share one partial keyboard update");
        require(!kobalt::keyboardEditDamage(QRegion(key).united(query).boundingRect(), keyboard,
                                            query)
                        && !kobalt::keyboardEditDamage(keyboard, keyboard, query)
                        && !kobalt::keyboardEditDamage(key, {}, query)
                        && !kobalt::keyboardEditDamage(QRegion(key) + QRect(0, 400, 20, 20),
                                                       keyboard, query),
                "Keyboard opening and unrelated panel damage must keep the original refresh policy");
        constexpr quint64 modes = 2 | 4 | 8, ordinary = (quint64(1) << 38) | 8;
        {
            // Nickel's keyboard: the edited text refreshes in partial mode;
            // the key and a window-sized policy keep their own.
            const QRect field(190, 392, 692, 112), glyphs(220, 410, 120, 70),
                    screen(0, 0, 1072, 1448);
            QVector<QPair<QRect, quint64>> typed{
                { field, ordinary }, { glyphs, ordinary }, { key, ordinary }, { screen, ordinary }
            };
            kobalt::partialEditorPolicies(typed, field, modes, 4);
            require(typed[0].second == ((ordinary & ~modes) | 4)
                            && typed[1].second == ((ordinary & ~modes) | 4),
                    "Text typed with Nickel's keyboard must refresh in partial mode");
            require(typed[2].second == ordinary && typed[3].second == ordinary,
                    "Keys and window-sized policies must keep their own refresh mode");
            QVector<QPair<QRect, quint64>> unchanged{ { field, ordinary } };
            kobalt::partialEditorPolicies(unchanged, {}, modes, 4);
            require(unchanged[0].second == ordinary,
                    "Without Nickel's keyboard editor the field keeps its policy");
        }
        using kobalt::completeKeyboardWaveform;
        require(completeKeyboardWaveform(key, keyboard, 8, ordinary, modes) == ordinary,
                "A native mode-only key policy must receive the text waveform so field/key damage can split");
        require(completeKeyboardWaveform(key, keyboard, 4, ordinary, modes)
                        == ((ordinary & ~modes) | 4),
                "Completing a keyboard waveform must preserve partial update mode");
        require(completeKeyboardWaveform(query, keyboard, 8, ordinary, modes) == 8
                        && completeKeyboardWaveform(key, {}, 8, ordinary, modes) == 8
                        && completeKeyboardWaveform(QRect(0, 0, 1072, 1448), keyboard, 8, ordinary,
                                                    modes)
                                == 8,
                "Keyboard policy completion must not change header, hidden-keyboard or screen policies");
        require(completeKeyboardWaveform(key, keyboard, 0, ordinary, modes) == 0
                        && completeKeyboardWaveform(key, keyboard, 12, ordinary, modes) == 12
                        && completeKeyboardWaveform(key, keyboard, 0x48, ordinary, modes) == 0x48,
                "Explicit waveforms and invalid update modes must keep their original policy");
        QVector<QPair<QRect, quint64>> policies{ { keyboard, ordinary },
                                                 { keyboard, (ordinary & ~modes) | 2 } };
        const auto policy = [&](const auto &entries) {
            return kobalt::commonKeyboardPolicy(entries, modes, 8, 2);
        };
        require(policy(policies) == ordinary,
                "Mixed native keyboard modes lost the full update policy");
        std::reverse(policies.begin(), policies.end());
        require(policy(policies) == ordinary, "Keyboard cache policy depends on widget flag order");
        QImage pixels(1072, 1448, QImage::Format_ARGB32);
        pixels.fill(Qt::white);
        kobalt::KeyboardRefreshCache cache;
        require(!cache.unchanged(&pixels, keyboard, keyboard, ordinary, false)
                        && cache.unchanged(&pixels, key, keyboard, policy(policies), true),
                "Identical keyboard pixels with mixed native modes bypass the refresh cache");
        pixels.setPixelColor(key.center(), Qt::black);
        require(!cache.unchanged(&pixels, key, keyboard, policy(policies), true),
                "A changed keyboard key was incorrectly suppressed");
        const quint64 partial = (ordinary & ~modes) | 4;
        require(!cache.unchanged(&pixels, key, keyboard, partial, true)
                        && !cache.unchanged(&pixels, key, keyboard, ordinary, true),
                "A new full keyboard update was suppressed after a partial update");
        policies[0].second ^= quint64(1) << 39;
        require(policy(policies) == 0,
                "Different keyboard waveforms were combined for refresh suppression");
        policies = { { key, ordinary | 2 } };
        require(policy(policies) == 0, "An invalid keyboard mode was accepted by the pixel cache");
    }
    for (const bool dark : { false, true }) {
        const QColor paper(dark ? Qt::black : Qt::white), ink(dark ? Qt::white : Qt::black);
        for (const auto edge : { Qt::TopEdge, Qt::BottomEdge, Qt::LeftEdge, Qt::RightEdge }) {
            const bool horizontal = edge == Qt::TopEdge || edge == Qt::BottomEdge;
            for (const qreal scale : { .5, .558, .75, 1., 1.116, 1.25, 2. }) {
                for (const qreal offset : { 0., .2, .4, .6, .8 }) {
                    QImage image(QSize(qCeil(100 * scale) + 2, qCeil(100 * scale) + 2),
                                 QImage::Format_ARGB32_Premultiplied);
                    image.fill(paper);
                    {
                        QPainter painter(&image);
                        painter.translate(offset, offset);
                        painter.scale(scale, scale);
                        kobalt::ui::paintEdges(painter, QRect(0, 0, 100, 100), edge, ink, 3);
                        // An opaque child touches the inner border on half of the edge.
                        const QRect child = edge == Qt::TopEdge ? QRect(50, 3, 50, 97)
                                : edge == Qt::BottomEdge        ? QRect(50, 0, 50, 97)
                                : edge == Qt::LeftEdge          ? QRect(3, 50, 97, 50)
                                                                : QRect(0, 50, 97, 50);
                        painter.fillRect(child, paper);
                    }
                    const int exposed = qRound(offset + 25 * scale),
                              covered = qRound(offset + 75 * scale);
                    int visibleInk = 0;
                    for (int across = 0; across < image.width(); ++across) {
                        const auto bare = image.pixelColor(horizontal ? exposed : across,
                                                           horizontal ? across : exposed);
                        const auto adjacent = image.pixelColor(horizontal ? covered : across,
                                                               horizontal ? across : covered);
                        require(bare == adjacent,
                                "An opaque neighbor clips a scaled border differently from transparent content");
                        visibleInk += bare == ink;
                    }
                    require(visibleInk > 0, "Pixel alignment erased a scaled border");
                }
            }
        }
    }
    for (const bool lower : { false, true }) {
        class Keyboard final : public kobalt::KeyboardController
        {
        public:
            explicit Keyboard(QWidget *host) : host(host) { }

            bool active = false;

            bool show() override
            {
                active = true;
                kobalt::platform::setKeyboardBounds(
                        host->window(), QRect(0, host->height() - 300, host->width(), 300));
                return true;
            }

            void hide() override
            {
                active = false;
                kobalt::platform::setKeyboardBounds(host->window(), QRect());
            }

            void place() override { }

            QWidget *host;
        };

        Keyboard *keyboard = nullptr;
        kobalt::DictionaryPanel panel(&reader, [&](QWidget *host, QWidget *) {
            require(host == &reader,
                    "The keyboard must belong to the reader, separately from the dictionary sheet");
            auto value = std::make_unique<Keyboard>(host);
            keyboard = value.get();
            return value;
        });
        panel.setBookFont(kobalt::ui::brandFont(kobalt::ui::metrics::chrome::titleText).family());
        const QRect selection(20, lower ? 20 : reader.height() - 80, 50, 40);
        kobalt::DictionaryResult missing;
        missing.received = missing.restored = true;
        missing.dictionary = "Spanish";
        missing.dictionaryId = "es";
        if (!lower)
            missing.html = "<p>A matching definition.</p>";
        panel.open("hablaban", missing, selection);
        const auto original = panel.geometry();
        auto *edit = panel.findChild<QPushButton *>("dictionaryEdit");
        auto *query = panel.findChild<QLineEdit *>("dictionaryQuery");
        auto *cancel = panel.findChild<QPushButton *>("dictionaryClose");
        auto *submit = panel.findChild<QPushButton *>("dictionarySubmit");
        auto *definition = panel.findChild<QWidget *>("dictionaryDefinition");
        const auto editImage = edit->grab().toImage().convertToFormat(QImage::Format_ARGB32);
        int editInk = 0;
        for (int y = 4; y < editImage.height() - 4; ++y)
            for (int x = 4; x < editImage.width() - 4; ++x)
                editInk += editImage.pixelColor(x, y) != edit->palette().color(QPalette::Window);
        require(editInk > 20, "The lookup edit button must paint its pencil icon");
        require(editImage.pixelColor(0, editImage.height() / 2).rgba()
                        == edit->palette().color(QPalette::Mid).rgba(),
                "The lookup edit cell needs a left divider");
        if (lower) {
            // Transparent text and opaque buttons must leave the same rule at
            // fractional preview positions, including Retina pixel scales.
            for (const qreal scale : { .33, .5, .558, .565, .75, 1., 1.116, 1.25, 2. }) {
                for (const qreal offset : { 0., .2, .4, .6, .8 }) {
                    QImage image(
                            QSize(qCeil(panel.width() * scale), qCeil(panel.height() * scale) + 1),
                            QImage::Format_ARGB32_Premultiplied);
                    image.fill(panel.palette().color(QPalette::Window));
                    {
                        QPainter painter(&image);
                        painter.translate(0, offset);
                        painter.scale(scale, scale);
                        panel.render(&painter);
                    }
                    const auto ink = panel.palette().color(QPalette::WindowText);
                    const auto rulePixels = [&](int x) {
                        int count = 0;
                        for (int y = 0;
                             y < qCeil(int(kobalt::ui::metrics::chrome::heavyRule) * scale) + 2;
                             ++y)
                            count += image.pixelColor(qRound(x * scale), y) == ink;
                        return count;
                    };
                    const int wordRule = rulePixels(int(kobalt::ui::metrics::chrome::inset) / 2);
                    require(wordRule > 0 && wordRule == rulePixels(edit->geometry().center().x())
                                    && wordRule == rulePixels(cancel->geometry().center().x()),
                            "Dictionary rule differs below transparent text and opaque buttons at a fractional pixel offset");
                }
            }
        }
        int requests = 0;
        QString requested;
        panel.requested = [&](const QString &value) {
            ++requests;
            requested = value;
        };
        edit->click();
        auto *heading = panel.findChild<QLabel *>("dictionaryWord");
        require(query->font().family() == heading->font().family()
                        && query->font().pixelSize() == heading->font().pixelSize(),
                "Editing the lookup must retain its heading font and size");
        require(query->isVisible() && keyboard->active && query->text() == "hablaban",
                "Lookup must remain editable with its current query, with or without a definition");
        require(panel.y() == 0 && panel.height() <= original.height() && definition->isVisible(),
                "Editing must move the compact dictionary sheet up and retain its definition");
        require(panel.geometry().bottom() < kobalt::platform::keyboardBounds(&reader).top(),
                "The dictionary sheet must not overlap its sibling keyboard");
        require(panel.findChild<QLabel *>("dictionaryEditHint")->isVisible(),
                "Editing must explain how to update the dictionary word");
        query->setText(" \n\t ");
        require(!submit->isEnabled(), "A blank lookup must not submit");
        keyboard->submitted();
        require(requests == 0 && query->isVisible(), "Keyboard submission must reject blank text");
        query->setText(QString::fromUtf8("  oír  "));
        keyboard->submitted();
        keyboard->submitted();
        require(requests == 1 && requested == QString::fromUtf8("oír") && !keyboard->active,
                "Keyboard submission must preserve accents, trim whitespace and run once");
        require(panel.geometry() == original && definition->isVisible() && !query->isVisible(),
                "Submission must restore the original dictionary sheet");
        require(panel.findChild<QPushButton *>("dictionarySelect")->accessibleDescription()
                        == "Spanish",
                "Editing must retain the selected dictionary");
        panel.open(requested, missing, selection);
        edit->click();
        require(query->text() == requested, "Reopening the editor must use the submitted lookup");
        query->setText("cancelled");
        cancel->click();
        require(requests == 1 && !keyboard->active && panel.geometry() == original,
                "Cancelling must retain the previous lookup without another request");
        edit->click();
        require(query->text() == requested, "Cancelled text must not replace the query");
        panel.hide();
        require(!keyboard->active && !query->hasFocus(),
                "Hiding lookup must dismiss its keyboard and focus");
        panel.open("another selection", missing, selection);
        edit->click();
        require(query->text() == "another selection",
                "A new selection must discard an unfinished edit");
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(query, &escape);
        require(!keyboard->active && !query->isVisible() && panel.isVisible(),
                "Escape must cancel the edit and retain the definition");
    }
}
