#pragma once
#include "ui/dialogs/modal_overlay.h"
#include "app/reader/settings/pages/styling_page.h"
#include "reading/style_sample.h"

namespace kobalt::reader {
// A Styling choice with a preview. The engine draws the preview's sample, so it
// can arrive after the sheet opens.
class StyleSampleSheet : public ui::ModalOverlay
{
public:
    using ui::ModalOverlay::ModalOverlay;
    // The sheet is wider than other choices so its samples are large enough to
    // read. It leaves the usual clearance at the screen edges.
    static int sheetWidth(const QWidget *parent);
    virtual StylingPage::Feature feature() const = 0;
    virtual void setSample(const StyleSample &sample) = 0;
    // Gives up the shared preview name before the closed sheet is deleted.
    virtual void retire() = 0;

protected:
    // Fills the screen behind the card and adds a header with the name and Close.
    void openCard(const QString &prefix, const QString &name);
};
} // namespace kobalt::reader
