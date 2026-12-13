#include "ui/controls/text.h"
#include "ui/controls/paging.h"
#include "ui/dialogs/popup_card.h"
#include "ui/style/theme.h"
#include "app/reader/settings/appearance_preview.h"
#include "app/reader/settings/settings_panel.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/controls/paged_text.h"
#include "app/reader/dictionaries/dictionary_panel.h"
#include "app/reader/navigation/link_panel.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void dismissedContent()
{
    using namespace kobalt;
    QWidget host;
    host.resize(1072, 1448);
    host.show();
    QImage image(600, 800, QImage::Format_RGB32);
    image.fill(Qt::white);
    reader::AppearancePreview preview(&host);
    preview.resize(400, 600);
    {
        reader::AppearancePreview::Content content;
        content.page = image.size();
        content.bodyHeight = image.height();
        content.body = image;
        content.header = image;
        content.footer = image;
        preview.setContent(content);
    }
    preview.show();
    preview.grab();
    require(!image.isDetached(), "Appearance preview did not retain its test image");
    preview.hide();
    preview.clear();
    require(image.isDetached(), "Dismissed appearance preview retained its image");

    reader::SettingsPanel settings(&host, {});
    settings.show();
    settings.settingsTabButtons[int(reader::SettingsPage::Styling)]->click();
    {
        StyleSample sample;
        sample.spreads = { { image, image } };
        sample.crops = { image };
        sample.details = { image };
        settings.setStylingSample(reader::SettingsPanel::AdvancedText::WordSpacing, sample);
    }
    require(!image.isDetached(), "Styling did not retain its test sample");
    settings.hide();
    require(image.isDetached(), "Closed Settings retained Styling sample images");

    ui::PrivateRichText rich;
    const auto font = ui::interfaceFont(28);
    rich.setFont(font);
    const QString html =
            QStringLiteral("<p>A long definition with several lines of text.</p>").repeated(80);
    rich.setHtml(html);
    rich.layout(300, 200);
    require(rich.pages() > 1 && !rich.lineRectangles().isEmpty(), "Rich text fixture is empty");
    rich.clear();
    require(rich.lineRectangles().isEmpty() && rich.height() == 0 && rich.font() == font,
            "Rich text clear retained layout or discarded its font");
    rich.setHtml(html);
    rich.layout(300, 200);
    require(rich.pages() > 1, "Cleared rich text cannot lay out new content");

    DictionaryPanel dictionary(&host);
    DictionaryResult result;
    result.received = result.restored = true;
    result.html = html;
    dictionary.open("word", result, QRect(100, 100, 30, 30));
    auto *definition =
            static_cast<ui::PagedText *>(dictionary.findChild<QWidget *>("dictionaryDefinition"));
    require(definition && definition->pages() > 1, "Dictionary fixture is not paginated");
    const int definitionPages = definition->pages();
    definition->setPage(1);
    host.hide();
    host.show();
    require(definition->pages() == definitionPages && definition->page() == 1,
            "Temporary reader hide discarded its dictionary");
    dictionary.dismiss();
    require(definition->pages() == 1 && definition->page() == 0,
            "Dismissed dictionary retained its definition");
    dictionary.open("word", result, QRect(100, 100, 30, 30));
    require(definition->pages() == definitionPages, "Dictionary failed to reopen the same content");
    host.hide();
    dictionary.dismiss();
    host.show();
    require(definition->pages() == 1, "Dictionary dismissal while the reader hid retained text");

    LinkPanel link(&host);
    LinkDetails details;
    details.kind = LinkKind::Footnote;
    details.html = html;
    link.open(details, QRect(100, 100, 30, 30));
    auto *note = static_cast<ui::PagedText *>(link.findChild<QWidget *>("linkText"));
    require(note && note->pages() > 1, "Footnote fixture is not paginated");
    const int notePages = note->pages();
    host.hide();
    host.show();
    require(note->pages() == notePages, "Temporary reader hide discarded its footnote");
    link.dismiss();
    require(note->pages() == 1 && note->page() == 0, "Dismissed footnote retained its text");
    link.open(details, QRect(100, 100, 30, 30));
    require(note->pages() == notePages, "Footnote failed to reopen the same content");
}

// The original search row measured the full label again after removing each
// character. Keep that simple rule as the reference for the faster fitter.
