#include "support/reading_density.h"
#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/rows/list_header.h"
#include "ui/dialogs/popup_card.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "assets/font_catalog.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QLabel>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/controls/paged_text.h"
#include "app/reader/dictionaries/dictionary_panel.h"
#include "app/reader/settings/pages/dictionaries_page.h"
#include "app/reader/panels/choice_screen.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkDictionaryPanel(QApplication &app, QWidget &reader)
{
    {
        kobalt::DictionaryPanel panel(&reader);
        panel.setCardMode(true, true);
        panel.open("Trevelyan", {}, QRect(100, 100, 40, 40), false, 0, {}, reader.rect());
        panel.setSaved(false);
        QVector<bool> changes;
        panel.saveToggled = [&](bool save) { changes.append(save); };
        auto *more = panel.findChild<QPushButton *>("dictionaryActions");
        require(more && more->isVisible(), "Dictionary actions are available");
        auto *save = panel.findChild<QPushButton *>("dictionarySave");
        require(save && save->isVisible() && save->accessibleName() == "Save to My Words",
                "The toolbar offers to save the word while its status is pending");
        const auto addWord = save->grab().toImage();
        more->click();
        require(!reader.findChild<QPushButton *>("dictionaryMenuSave"),
                "More must not duplicate the toolbar save action");
        // The asynchronous check found an earlier entry while More was open.
        panel.setSaved(true);
        require(save->isChecked() && save->accessibleName() == "Remove from My Words"
                        && changes.isEmpty(),
                "The toolbar reflects the earlier entry without changing it");
        const auto savedWord = save->grab().toImage();
        const QPoint paper(addWord.width() / 4, addWord.height() / 4);
        require(savedWord != addWord && savedWord.pixelColor(paper) == addWord.pixelColor(paper),
                "Saving changes the book without inverting the toolbar cell");
        panel.setSaved(false);
        require(save->grab().toImage() == addWord, "Removing a word restores the plus");
    }
    {
        kobalt::DictionaryPanel panel(&reader);
        kobalt::DictionaryResult entry;
        entry.received = true;
        entry.dictionary = "English monolingual";
        entry.dictionaryId = "downloaded:en-en";
        entry.html = "<p>A surname from Cornwall.</p>";
        entry.source = QString::fromUtf8("WordNet 3.0 · English Wiktionary");
        panel.open("Trevelyan", entry, QRect(100, 100, 40, 40));
        app.processEvents();
        auto *body = dynamic_cast<kobalt::ui::PagedText *>(
                panel.findChild<QWidget *>("dictionaryDefinition"));
        require(body->pages() == 1,
                "Compact dictionary sources must not add a page to a short definition");
        if (qEnvironmentVariableIsSet("KOBALT_DICTIONARY_CONTROLS_CAPTURE"))
            panel.grab().save(qEnvironmentVariable("KOBALT_DICTIONARY_CONTROLS_CAPTURE")
                              + "/source-footer.png");
        const auto before = body->grab().toImage();
        panel.open("Trevelyan", entry, QRect(100, 100, 40, 40));
        require(body->grab().toImage() == before,
                "Unchanged dictionary source layout changed its pixels");
        reader.resize(720, 1448);
        panel.open("Trevelyan", entry, QRect(100, 100, 40, 40));
        require(body->pages() == 1, "Narrow source footer must remain compact");
        const auto capturePath = qEnvironmentVariable("KOBALT_DICTIONARY_CONTROLS_CAPTURE");
        const auto *resize = panel.findChild<QWidget *>("dictionaryResize");
        for (const bool expanded : { false, true }) {
            reader.resize(expanded ? 1072 : 720, 1448);
            panel.setCardMode(expanded, expanded);
            const auto layout = expanded ? QStringLiteral("expanded") : QStringLiteral("narrow");
            const QRect anchor(100, 100, 40, 40);
            for (const bool downloaded : { false, true }) {
                entry.dictionaryId = downloaded ? "downloaded:en-en" : "native";
                entry.source = downloaded
                        ? QString::fromUtf8("WordNet 3.0 · English Wiktionary")
                        : QString::fromUtf8(
                                  "<p>© Sample Dictionary Press. All rights reserved.</p>");
                panel.open("Trevelyan", entry, anchor, false, 0, {}, reader.rect());
                require(resize && resize->isVisible() == expanded,
                        "Attribution fixture did not open in the expected dictionary layout");
                require(body->pages() == 1, "Short dictionary attribution must fit on one page");
                if (!capturePath.isEmpty())
                    panel.grab().save(capturePath + "/" + layout
                                      + (downloaded ? "-source.png" : "-copyright.png"));
            }
        }
        reader.resize(1072, 1448);
    }
    {
        kobalt::DictionaryPanel panel(&reader);
        QVector<kobalt::DictionaryChoice> choices{ { "en", "English" },
                                                   { "en-nl", "English to Dutch" } };
        panel.setChoices(choices);
        kobalt::DictionaryResult result;
        result.received = true;
        result.html = "<p>A definition.</p>";
        result.dictionary = "English to Dutch";
        panel.open("word", result, QRect(100, 100, 40, 40));
        auto *selector = panel.findChild<QPushButton *>("dictionarySelect");
        const int currentWidth = selector->width();
        const auto wordBounds = panel.findChild<QLabel *>("dictionaryWord")->geometry();
        require(currentWidth > int(kobalt::ui::metrics::chrome::cellWidth)
                        && selector->text().isEmpty(),
                "Dictionary selection must leave room for its icon and menu arrow");
        require(selector->accessibleDescription() == result.dictionary,
                "The current dictionary name must remain available to accessibility");
        choices.append({ "long", QString(100, 'W') });
        panel.setChoices(choices);
        panel.open("word", result, QRect(100, 100, 40, 40));
        require(selector->width() == currentWidth,
                "A different dictionary's long name must not widen the current selector");
        result.dictionary = "English";
        panel.open("word", result, QRect(100, 100, 40, 40));
        require(selector->width() == currentWidth
                        && panel.findChild<QLabel *>("dictionaryWord")->geometry() == wordBounds,
                "Changing dictionary names must not move or resize the lookup header");
        result.dictionary = "English monolingual";
        panel.open("word", result, QRect(100, 100, 40, 40));
        require(selector->width() == currentWidth
                        && selector->accessibleDescription() == result.dictionary,
                "A long dictionary name must retain the same icon cell and update accessibility");
        if (qEnvironmentVariableIsSet("KOBALT_DICTIONARY_CONTROLS_CAPTURE"))
            panel.grab().save(qEnvironmentVariable("KOBALT_DICTIONARY_CONTROLS_CAPTURE")
                              + "/icon-selector.png");
    }
    // The device's dictionaries share a section regardless of the book or selection.
    {
        kobalt::DictionaryPanel panel(&reader);
        panel.setChoices({ { "en", "English", "en", true },
                           { "fr", "French", "fr", true },
                           { "folder:en", "English StarDict", "en", true } });
        kobalt::DictionaryResult entry;
        entry.received = true;
        entry.dictionaryId = "fr";
        entry.dictionary = "French";
        entry.html = "<p>A definition.</p>";
        auto *selector = panel.findChild<QPushButton *>("dictionarySelect");
        auto *choices = panel.findChild<QWidget *>("dictionaryChoices");
        for (const auto &language : { QStringLiteral("en"), QString() }) {
            panel.setLanguage(language);
            panel.open("word", entry, QRect(100, 100, 40, 40));
            selector->click();
            QStringList headings;
            for (auto *child : choices->children()) {
                auto *header = dynamic_cast<kobalt::ui::ListHeader *>(child);
                if (header && header->isVisible())
                    headings.append(header->leftLabel()->text());
            }
            const QStringList expected{ "Built-in",
                                        language.isEmpty() ? "Installed" : "For English" };
            require(headings == expected,
                    "Native dictionaries must have their own heading above the StarDict section");
            auto *french = choices->findChild<QPushButton *>("dictionaryChoice1");
            require(french && french->isChecked(),
                    "The selected French dictionary must keep its check mark");
            selector->click();
        }
    }
    // Choices that fit without a pager stay on one page.
    {
        reader.resize(1448, 1072);
        kobalt::DictionaryPanel panel(&reader);
        panel.setChoices({ { "en", "English", "en", true }, { "folder:en", "StarDict", "en" } });
        kobalt::DictionaryResult entry;
        entry.received = true;
        entry.dictionaryId = "en";
        entry.html = "<p>A definition.</p>";
        panel.open("word", entry, QRect(100, 100, 40, 40));
        panel.findChild<QPushButton *>("dictionarySelect")->click();
        auto *choices = panel.findChild<QWidget *>("dictionaryChoices");
        require(choices->findChild<QPushButton *>("dictionaryChoice1")
                        && panel.rect().contains(choices->geometry()),
                "Two dictionaries that fit were split over two pages");
        reader.resize(1072, 1448);
    }
    kobalt::DictionaryPanel dictionary(&reader);
    QVector<kobalt::DictionaryChoice> dictionaries;
    for (int i = 0; i < 31; ++i)
        dictionaries.append(
                { QString::number(i), QString("Dictionary %1").arg(i), i < 7 ? "en" : "es" });
    dictionary.setChoices(dictionaries);
    dictionary.setLanguage("en");
    kobalt::DictionaryResult result;
    result.dictionary = "Dictionary 8";
    result.dictionaryId = "8";
    result.received = true;
    result.html = QString("<p>A definition long enough to require several pages.</p>").repeated(50);
    for (const auto size : { QSize(1072, 1448), QSize(1448, 1072), QSize(720, 1448) }) {
        reader.resize(size);
        dictionary.open("word", result, QRect(100, 100, 40, 40));
        app.processEvents();
        auto *definition = dynamic_cast<kobalt::ui::PagedText *>(
                dictionary.findChild<QWidget *>("dictionaryDefinition"));
        auto *definitionPager =
                dictionary.findChild<QPushButton *>("dictionaryNext")->parentWidget();
        require(definitionPager && definitionPager->isVisible(), "Long definition lacks its pager");
        const int standardPages = definition->pages();
        dictionary.setDefinitionFont({}, 140);
        app.processEvents();
        require(definition->pages() > standardPages,
                "Larger dictionary text did not repaginate the definition");
        dictionary.setDefinitionFont("IBM Plex Mono", 120);
        require(definition->textFont().family() == "IBM Plex Mono"
                        && definition->textFont().pixelSize()
                                == qRound(int(kobalt::ui::metrics::chrome::labelText) * 1.2),
                "Dictionary font override was not applied to definition text");
        dictionary.setDefinitionFont({}, 100);
        app.processEvents();
        const QRect definitionGeometry = definition->geometry();
        const int definitionPages = definition->pages();
        dictionary.findChild<QPushButton *>("dictionarySelect")->click();
        app.processEvents();
        require(definition->geometry() == definitionGeometry
                        && definition->pages() == definitionPages,
                "Dictionary picker changed definition geometry or pagination");
        auto *choices = dictionary.findChild<QWidget *>("dictionaryChoices");
        auto *count = dictionary.findChild<QLabel *>("dictionaryChoicesPages");
        // A narrow sheet uses compact header cells.
        const int closeWidth = kobalt::isNarrowWidth(dictionary.width(), kobalt::ui::density())
                ? int(kobalt::ui::metrics::chrome::compactCellWidth)
                : int(kobalt::ui::metrics::chrome::cellWidth);
        require(dictionary.findChild<QPushButton *>("dictionaryClose")->size()
                        == QSize(closeWidth, kobalt::ui::metrics::chrome::actionHeight),
                "Dictionary close is not a full header cell");
        require(dictionary.x() == 0 && dictionary.width() == reader.width(),
                "Dictionary sheet does not span the screen");
        require(!definitionPager->isVisible(),
                "Definition pager remains visible under dictionary choices");
        require(count->isVisible() && count->text().contains(" of "),
                "Dictionary choices lack a page count");
        require(dictionary.rect().contains(choices->geometry()),
                "Dictionary choices exceed their panel");
        bool selected = false;
        for (auto *button : choices->findChildren<QPushButton *>()) {
            if (!button->isVisible())
                continue;
            require(choices->rect().contains(
                            QRect(button->mapTo(choices, QPoint()), button->size())),
                    "Dictionary choice or pager is clipped");
            if (button->objectName().startsWith("dictionaryChoice") && button->isCheckable())
                require(button->height() == kobalt::ui::metrics::lookup::choiceHeight,
                        "Dictionary choice row lost its compact height");
            selected |= button->isChecked() && button->text() == result.dictionary;
        }
        require(selected, "Dictionary picker did not open at the selected dictionary");
        if (qEnvironmentVariableIsSet("KOBALT_DICTIONARY_CONTROLS_CAPTURE"))
            dictionary.grab().save(
                    qEnvironmentVariable("KOBALT_DICTIONARY_CONTROLS_CAPTURE")
                    + QString("/chooser-%1-%2.png").arg(size.width()).arg(size.height()));

        QSet<QString> reached;
        const auto firstPage = count->text();
        int turns = 0, maximumChoices = 0;
        do {
            int visibleChoices = 0;
            QVector<QRect> cells;
            for (auto *button : choices->findChildren<QPushButton *>()) {
                if (!button->isVisible() || !button->objectName().startsWith("dictionaryChoice")
                    || !button->isCheckable())
                    continue;
                ++visibleChoices;
                require(!reached.contains(button->text()),
                        "Dense dictionary chooser repeats a dictionary across pages");
                reached.insert(button->text());
                for (const auto &cell : cells)
                    require(!cell.intersects(button->geometry()),
                            "Dense dictionary choices overlap");
                cells.append(button->geometry());
                if (size.width() >= kobalt::ui::px(900) && button->x() == 0) {
                    const auto image = button->grab().toImage();
                    require(image.pixelColor(image.width() - 1, image.height() / 2)
                                    == kobalt::ui::dividerColor(button),
                            "Dictionary columns lack their vertical separator");
                }
                require(choices->rect().contains(button->geometry()),
                        "Dense dictionary choice escapes the sheet");
            }
            maximumChoices = qMax(maximumChoices, visibleChoices);
            dictionary.findChild<QPushButton *>("dictionaryChoicesNext")->click();
            require(++turns < 40, "Dense dictionary chooser did not wrap");
        } while (count->text() != firstPage);
        require(reached.size() == dictionaries.size(),
                "Dense dictionary chooser lost installed dictionaries");
        if (size.width() >= kobalt::ui::px(900))
            require(maximumChoices >= 4,
                    "Two-column dictionary chooser did not increase visible options");

        dictionary.findChild<QPushButton *>("dictionarySelect")->click();
        app.processEvents();
        require(definitionPager->isVisible() && definition->geometry() == definitionGeometry
                        && definition->pages() == definitionPages,
                "Closing dictionary choices did not restore the definition pager without reflow");
    }
    // The header names the word before the dictionary, in the book face. A
    // word the face cannot draw in full is drawn in the interface sans. The
    // Latin-only title serif stands in for the book face here.
    {
        auto *word = dictionary.findChild<QLabel *>("dictionaryWord");
        auto *select = dictionary.findChild<QPushButton *>("dictionarySelect");
        const auto serif = kobalt::ui::brandFont(kobalt::ui::metrics::chrome::titleText).family();
        dictionary.setBookFont(serif);
        const auto familyFor = [&](const QString &text) {
            dictionary.open(text, result, QRect(100, 100, 40, 40));
            app.processEvents();
            word->ensurePolished();
            return word->font().family();
        };
        require(familyFor("sister") == serif && word->text() == "sister",
                "The dictionary header does not show the word in the book face");
        require(word->geometry().right() < select->x(),
                "The word overlaps the dictionary selector");
        require(familyFor(QString::fromUtf8("αδελφή")) != serif,
                "A Greek word used a Latin-only book face");
        require(familyFor(QString::fromUtf8("tiếng")) != serif,
                "A partly covered word mixed the book face with fallback glyphs");
        familyFor(QString(200, 'm'));
        require(word->text().endsWith(QString::fromUtf8("…"))
                        && word->geometry().right() < select->x(),
                "A long word was not cut before the selector");
    }
    reader.hide();
}
