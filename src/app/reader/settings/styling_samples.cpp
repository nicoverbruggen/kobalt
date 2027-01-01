#include "styling_samples.h"
#include "dialogs/ruled_lines_sheet.h"
#include "settings_panel.h"
#include "style_illustrations.h"
#include "model/appearance.h"
#include "reading/reader_session.h"
#include "support/reading_density.h"
#include "ui/style/metrics.h"
#include "ui/style/scale.h"
#include <QPointer>

namespace kobalt::reader {
namespace {
using Feature = StylingPage::Feature;

StyleSampleRequest sampleRequest(SettingsPanel &panel, Feature feature, QSize page,
                                 QJsonObject settings)
{
    const auto &draft = panel.stylingPage.draft();
    draft.applyToSample(settings);
    StyleSampleRequest request;
    switch (feature) {
    case Feature::Justification:
        // Keep Alice's first paragraph at the same measure on every screen.
        // Only the break algorithm changes between the two samples.
        request.key = "smart_justification";
        request.values = { false, true };
        request.settings = styleSamplePageSettings(settings);
        request.settings["font_pixels"] = 40;
        request.settings["margin_pixels"] = 32;
        request.settings["top_margin_pixels"] = 0;
        request.settings["hyphenation"] = QStringLiteral("off");
        request.page = { 766, 1000 };
        request.crop = { 766, 240 };
        request.cropRatio = qreal(ui::designPpi) / ui::density();
        return request;
    case Feature::WordSpacing:
    case Feature::Tracking: {
        // Use the book's typography. Tracking only affects justified lines.
        request.settings = settings;
        if (feature == Feature::Tracking) {
            request.key = "justification_tracking";
            request.values = { 0, 5, 15 };
            request.settings["text_alignment"] = QStringLiteral("justify");
        } else {
            request.key = "word_spacing";
            request.values = { draft.wordSpacing };
        }
        const int margin = settings.value("margin_pixels").toInt();
        request.page = panel.stylingTextPageSize(page, margin);
        // The sheet adds its own paper above and below the first lines.
        // Its narrower page can fit different margins than the book.
        request.settings["top_margin_pixels"] = 0;
        request.settings["bottom_margin_pixels"] = 0;
        const auto crop = panel.stylingCropSize(request.page, margin);
        // Keep a little paper beside the text.
        const int side = qMin(margin, int(ui::px(16)));
        request.cropOrigin = { margin - side, 0 };
        request.crop = { qMin(request.page.width(), crop.width() + 2 * side), crop.height() };
        break;
    }
    case Feature::RuledLines: {
        // Use the book's typography on a page as wide as the sheet, so the
        // lines can run to its edges. The sample drops the half line at
        // the end.
        request.key = "ruled_lines";
        request.values = { QStringLiteral("off"), QStringLiteral("solid"),
                           QStringLiteral("dotted") };
        request.settings = settings;
        request.settings["margin_pixels"] = int(ui::metrics::chrome::inset);
        request.settings["top_margin_pixels"] = 0;
        request.settings["bottom_margin_pixels"] = 0;
        request.page = { RuledLinesSheet::previewWidth(panel.parentWidget()), page.height() };
        const int pitch = settings.value("font_pixels").toInt()
                * settings.value("line_spacing").toInt() / 100;
        request.crop = { request.page.width(),
                         qMin(page.height(), RuledLinesSheet::previewLines * pitch + pitch / 2) };
        break;
    }
    case Feature::HangingPunctuation: {
        // Keep both guides and enough paper to show the overhang.
        request.key = "hanging_punctuation";
        request.values = { false, true };
        const qreal ratio = qMax<qreal>(1, panel.devicePixelRatio());
        const auto pixels = [ratio](int size) { return qRound(readingPixels(size) * ratio); };
        request.settings = settings;
        request.settings["text_alignment"] = QStringLiteral("justify");
        request.settings["hyphenation"] = QStringLiteral("on");
        request.settings["font_face"] = QString(defaultFontFace);
        request.settings["font_pixels"] = pixels(40);
        request.settings["line_spacing"] = 130;
        request.settings["line_spacing_version"] = 1;
        request.settings["margin_pixels"] = pixels(48);
        request.settings["top_margin_pixels"] = 0;
        request.page = { pixels(650), pixels(1000) };
        request.crop = { request.page.width(), pixels(300) };
        request.marginGuides = true;
        request.cropRatio = ratio;
        break;
    }
    case Feature::ParagraphSpacing: {
        // Leave room beside the paragraphs to show first-line indentation.
        request.key = "paragraph_spacing";
        request.values = { draft.paragraphSpacing };
        request.settings = styleSamplePageSettings(settings);
        request.page = styleSamplePageSize();
        request.settings["font_pixels"] = readingPixels(30);
        request.settings["paragraph_indent"] = draft.paragraphIndent;
        request.settings["paragraph_indent_skip_opening"] = draft.skipOpeningIndent;
        const int margin = readingPixels(96), paper = readingPixels(64);
        request.settings["margin_pixels"] = margin;
        request.cropOrigin = { margin - paper, styleSampleReadingArea().top() };
        request.crop = { request.page.width() - 2 * margin + 2 * paper, readingPixels(640) };
        break;
    }
    case Feature::Pagination:
    case Feature::VerticalSpacing:
        request.settings = styleSamplePageSettings(settings);
        request.page = styleSamplePageSize();
        if (feature == Feature::Pagination) {
            request.key = "widows_orphans";
            request.values = { QStringLiteral("publisher"), QStringLiteral("avoid"),
                               QStringLiteral("allow") };
        } else {
            request.key = "vertical_justification";
            request.values = { QStringLiteral("off"), QStringLiteral("center"),
                               QStringLiteral("expand") };
            request.readingArea = styleSampleReadingArea();
            request.detail = panel.stylingEdgeSize(request.page);
        }
        break;
    }
    if (feature != Feature::Tracking && feature != Feature::RuledLines)
        request.thumbnail =
                panel.stylingPageSize(request.page, feature == Feature::VerticalSpacing);
    return request;
}
} // namespace

void StylingSamples::cancel()
{
    for (const auto &render : renders)
        render->store(true);
    renders.clear();
}

void StylingSamples::show(SettingsPanel &panel, StylingPage::Feature feature,
                          const ReaderSession &session, QSize page, bool landscape, bool dark,
                          const QJsonObject &fallbackFaces)
{
    if (feature == Feature::Justification)
        return showJustification(panel, session.fontInputs(), dark);
    auto settings = styleSampleSettings(session.state());
    settings["dark_mode"] = dark;
    for (const auto *key : appearance::fallbackFontKeys)
        settings[key] = fallbackFaces.value(key).toString();
    auto request = sampleRequest(panel, feature, page, settings);
    if (feature == Feature::Pagination || feature == Feature::VerticalSpacing) {
        panel.setStylingSample(feature, drawStyleIllustration(request));
        return;
    }
    render(panel, feature, session.fontInputs(), std::move(request), landscape);
}

void StylingSamples::showJustification(SettingsPanel &panel, const EngineFontInputs &fonts,
                                       bool dark)
{
    QJsonObject settings;
    settings["dark_mode"] = dark;
    auto request = sampleRequest(panel, Feature::Justification, {}, settings);
    render(panel, Feature::Justification, fonts, std::move(request), false);
}

void StylingSamples::render(SettingsPanel &panel, Feature feature, const EngineFontInputs &fonts,
                            StyleSampleRequest request, bool landscape)
{
    if (auto old = renders.take(feature))
        old->store(true);
    const auto key = styleSampleKey(fonts, request);
    StyleSample cached;
    if (cache.find(landscape, key, &cached)) {
        panel.setStylingSample(feature, cached);
        return;
    }
    panel.setStylingSample(feature, {});
    renders[feature] = request.cancelled = std::make_shared<std::atomic_bool>(false);
    ++pending;
    renderStyleSample(fonts, request, this,
                      [this, panel = QPointer<SettingsPanel>(&panel), feature,
                       cancelled = request.cancelled, landscape, key](StyleSample sample) {
                          --pending;
                          if (cancelled->load())
                              return;
                          renders.remove(feature);
                          if (!panel || !sample.valid())
                              return;
                          cache.insert(landscape, key, sample);
                          panel->setStylingSample(feature, sample);
                      });
}
} // namespace kobalt::reader
