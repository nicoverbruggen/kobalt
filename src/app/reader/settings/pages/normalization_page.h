#pragma once
#include <QHash>
#include <QJsonObject>
#include <functional>

class QButtonGroup;
class QWidget;

namespace kobalt::ui {
class DescribedOption;
class Panel;
} // namespace kobalt::ui

namespace kobalt::reader {
class NormalizationPage
{
public:
    NormalizationPage() = default;
    NormalizationPage(const NormalizationPage &) = delete;
    NormalizationPage &operator=(const NormalizationPage &) = delete;

    // Build once in the existing stack page. The preset selector stays in the
    // viewport above the paged rules. Qt parents own both sets of controls.
    void build(QWidget *page, QWidget *viewport,
               const std::function<void(QWidget *)> &widgetCreated);
    void setPresetVisible(bool visible);
    int fitPreset(int left, int width);

    // Updating the draft is silent. Only a user choice sends the complete draft.
    void setDraft(const QJsonObject &current);
    std::function<void(QJsonObject)> chosen;

private:
    void choose(const QJsonObject &next);
    ui::Panel *presetBox = nullptr;
    QButtonGroup *presets = nullptr;
    QHash<QString, ui::DescribedOption *> options;
    QJsonObject draft;
};
} // namespace kobalt::reader
