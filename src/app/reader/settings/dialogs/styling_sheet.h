#pragma once
#include "ui/dialogs/modal_overlay.h"
#include "app/reader/settings/pages/styling_page.h"
#include "reading/style_sample.h"
#include <QBoxLayout>
#include <QPointer>
#include <functional>

namespace kobalt::reader {
class SettingsPanel;

class StylingSheet final : public ui::ModalOverlay
{
public:
    using AdvancedText = StylingPage::Feature;

    // Another choice for the same setting, shown below the description. It can
    // only be changed while the setting itself is on.
    struct Detail
    {
        QString name;
        // The string key of the heading. Each value adds its name to it.
        const char *key;
        QStringList values;
        int current;
        std::function<void(int)> chosen;
    };

    explicit StylingSheet(QWidget *parent);
    void configure(SettingsPanel &panel, AdvancedText feature, int current,
                   std::function<void(int)> chosen, const QString &alignment, int secondary,
                   std::function<void(int, int)> pairChosen, bool skipOpening,
                   std::function<void(int, int, bool)> paragraphChosen,
                   const QVector<Detail> &details = {});

    AdvancedText feature() const { return stylingFeature; }

    void setSample(const StyleSample &sample);
    void retire();
    static int sheetWidth(const QWidget *parent);

private:
    void fitStylingCard();
    void showStylingPreview();
    QPointer<QWidget> stylingPreview;
    QPointer<QBoxLayout> detailRows;
    std::function<void()> stylingSampleReady;
    AdvancedText stylingFeature = AdvancedText::WordSpacing;
    int stylingChoice = 0;
    StyleSample sample;
};
} // namespace kobalt::reader
