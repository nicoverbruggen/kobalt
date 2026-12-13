#include "support/reading_density.h"
#include "ui/controls/text.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/paging.h"
#include "ui/dialogs/popup_card.h"
#include "ui/style/theme.h"
#include "assets/font_catalog.h"
#include "ui/style/qt_font.h"
#include "support/percentage_text.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/controls/paged_text.h"
#include "app/reader/dictionaries/dictionary_panel.h"
#include "app/reader/settings/pages/dictionaries_page.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkReadingCard(QApplication &app)
{
    {
        const QString entry =
                "<a name='sample' /><b>sample</b> - noun</p><var><variant name='samples' /></var><p><ol><li>First meaning.</li><li>Second meaning.</li></ol></p></w>";
        QTextDocument document;
        document.setHtml(kobalt::DictionaryPanel::formatDefinition(entry.repeated(3)));
        int headings = 0;
        for (auto block = document.begin(); block.isValid(); block = block.next())
            if (block.text().startsWith("sample - noun")) {
                ++headings;
                require(!block.textList(),
                        "Later dictionary entry heading inherited a definition list");
            }
        require(headings == 3, "Dictionary formatting lost an entry heading");
        const QString ordinary = "<p>A regular definition.</p><ol><li>A meaning.</li></ol>";
        require(kobalt::DictionaryPanel::formatDefinition(ordinary) == ordinary,
                "Kobo normalization changed ordinary dictionary HTML");
    }
    {
        using kobalt::ReadingCard;
        require(ReadingCard::bodyLineHeight(100) == 0 && ReadingCard::bodyLineHeight(120) == 110
                        && ReadingCard::bodyLineHeight(140) == 120,
                "Default dictionary font changed its automatic leading");
        require(ReadingCard::bodyLineHeight(80, true) == 120
                        && ReadingCard::bodyLineHeight(100, true) == 120
                        && ReadingCard::bodyLineHeight(120, true) == 132
                        && ReadingCard::bodyLineHeight(140, true) == 144,
                "Custom dictionary font did not add twenty percent to its automatic leading");
    }
    {
        QWidget host;
        host.resize(800, 900);
        kobalt::ui::PagerBar outer(&host, "outer");
        QWidget nested(&host);
        nested.resize(600, 600);
        kobalt::ui::PagerBar inner(&nested, "inner");
        outer.setPage(0, 3, {}, true);
        inner.setPage(1, 2);
        int outerTurns = 0, innerTurns = 0;
        QObject::connect(outer.next, &QPushButton::clicked, [&] { ++outerTurns; });
        QObject::connect(inner.previous, &QPushButton::clicked, [&] { ++innerTurns; });
        host.show();
        app.processEvents();
        require(kobalt::ui::turnVisiblePageControl(&host, 1) && outerTurns == 0,
                "End of nested text paged the list behind it");
        require(kobalt::ui::turnVisiblePageControl(&host, -1) && innerTurns == 1,
                "Hardware paging missed the nested pager");
        nested.hide();
        require(kobalt::ui::turnVisiblePageControl(&host, 1) && outerTurns == 1,
                "Hidden nested pager intercepted a hardware turn");
    }
}
