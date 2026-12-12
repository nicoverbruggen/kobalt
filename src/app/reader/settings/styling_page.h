#pragma once
#include <QJsonObject>
#include <QString>
#include <functional>

class QWidget;

namespace kobalt::ui {
class CaptionButton;
class DescribedOption;
} // namespace kobalt::ui

namespace kobalt::reader {
struct SettingsCheck;

class StylingPage
{
public:
    StylingPage() = default;
    StylingPage(const StylingPage &) = delete;
    StylingPage &operator=(const StylingPage &) = delete;

    enum class Feature {
        WordSpacing,
        Tracking,
        HangingPunctuation,
        Pagination,
        VerticalSpacing,
        ParagraphSpacing
    };

    struct Values
    {
        QString preset;
        int wordSpacing, paragraphSpacing, paragraphIndent, tracking;
        bool hangingPunctuation;
        QString widowsOrphans, verticalSpacing;
    };

    // Owned by the reader so edits survive a rebuild of the lazy page.
    struct Draft
    {
        int wordSpacing = 100;
        int paragraphSpacing = -1, paragraphIndent = -1;
        bool skipOpeningIndent = true;
        QJsonObject normalization;
        int tracking = 0;
        bool hangingPunctuation = false;
        QString widowsOrphans = "publisher";
        QString verticalSpacing = "off", verticalSpacingScope = "all";

        static Draft load(const QJsonObject &state, const QJsonObject &preferences);
        void restoreDefaults();
        Values captions() const;
        int choice(Feature feature) const;
        void applyToSample(QJsonObject &settings) const;
        void applyToPreferences(QJsonObject &next) const;
        void applyToBook(QJsonObject &settings, const QJsonObject &saved) const;

    private:
        void applyText(QJsonObject &settings) const;
    };

    void build(QWidget *content, std::function<void()> openNormalization);
    void bindContent(SettingsCheck &hideNonlinear, SettingsCheck &inpageFootnotes);
    void setCaptions(const Values &values);
    static QString paragraphSpacingLabel(int percent);
    std::function<void(Feature)> requested;

private:
    ui::DescribedOption *hideNonlinearOption = nullptr;
    ui::DescribedOption *inpageFootnotesOption = nullptr;
    ui::CaptionButton *verticalSpacingButton = nullptr;
    ui::CaptionButton *wordSpacingButton = nullptr, *trackingButton = nullptr,
                      *hangingPunctuationButton = nullptr, *widowsOrphansButton = nullptr;
    ui::CaptionButton *paragraphSpacingButton = nullptr, *beautifierButton = nullptr;
};
} // namespace kobalt::reader
