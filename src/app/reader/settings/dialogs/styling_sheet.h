#pragma once
#include "style_sample_sheet.h"
#include <QPointer>
#include <functional>

namespace kobalt::reader {
class SettingsPanel;

class StylingSheet final : public StyleSampleSheet
{
public:
    using AdvancedText = StylingPage::Feature;
    explicit StylingSheet(QWidget *parent);
    void configure(SettingsPanel &panel, AdvancedText feature, int current,
                   std::function<void(int)> chosen, const QString &alignment, int secondary,
                   std::function<void(int, int)> pairChosen, bool skipOpening,
                   std::function<void(int, int, bool)> paragraphChosen);

    AdvancedText feature() const override { return stylingFeature; }

    void setSample(const StyleSample &sample) override;
    void retire() override;

private:
    void fitStylingCard();
    void showStylingPreview();
    QPointer<QWidget> stylingPreview;
    std::function<void()> stylingSampleReady;
    AdvancedText stylingFeature = AdvancedText::WordSpacing;
    int stylingChoice = 0;
    StyleSample sample;
};
} // namespace kobalt::reader
