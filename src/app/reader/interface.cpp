#include "app/reader_interface.h"
#include "app/reader_window.h"
#include "app/reader/settings/header_footer_style.h"
#include "app/reader/window/opening.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "support/reading_density.h"

namespace kobalt {
QSize ReaderInterface::readingViewport(QSize screen, const QJsonObject &preferences,
                                       ReaderBrand brand) const
{
    namespace reading = ui::metrics::reading;
    const bool phone = isPhoneScreen(screen, ui::density());
    const auto chrome = reader::selectHeaderFooter(preferences, phone, brand).layout;
    screen.rheight() -=
            (chrome.header() ? reading::stripHeight(chrome.headerSize, chrome.stripPadding) : 0)
            + (chrome.footer() ? reading::stripHeight(chrome.footerSize, chrome.stripPadding) : 0)
            + (chrome.progressBar ? reading::progressHeight : 0);
    return screen;
}

const ReaderInterface &readerInterface()
{
    static const ReaderInterface implementation{
        createReaderWindow,
        [](QWidget *background, const QJsonObject &preferences,
           PresentationFactory presentation) -> std::unique_ptr<ReaderOpeningView> {
            // The opening screen uses the first fonts, so choose their weight here.
            ui::setInterfaceWeight(ui::heavierTextSteps);
            return createOpening(background, preferences, std::move(presentation));
        },
        createOpeningSurface, ui::setDensity, ui::setLargeText
    };
    return implementation;
}
} // namespace kobalt
