#pragma once
#include "render/ruled_lines.h"
#include <QJsonObject>
#include <QString>
#include <functional>

class QWidget;

namespace kobalt::ui {
class CaptionButton;
class DescribedOption;
} // namespace kobalt::ui

namespace kobalt::reader {
class SettingsPanel;
struct SettingsCheck;

class StylingPage
{
public:
    StylingPage() = default;
    StylingPage(const StylingPage &) = delete;
    StylingPage &operator=(const StylingPage &) = delete;

    enum class Feature {
        WordSpacing,
        Justification,
        Tracking,
        HangingPunctuation,
        RuledLines,
        Pagination,
        VerticalSpacing,
        ParagraphSpacing
    };

    // The values of the ruled lines settings. The offset is in points.
    struct RuledLines
    {
        render::RuledLines::Style style;
        render::RuledLines::Shade shade;
        render::RuledLines::Width width;
        int offset;
    };

    struct Values
    {
        QString preset;
        int wordSpacing, paragraphSpacing, paragraphIndent, tracking;
        bool smartJustification, hangingPunctuation;
        QString ruledLines, widowsOrphans, verticalSpacing;
    };

    struct Draft
    {
        int wordSpacing = 100;
        int paragraphSpacing = -1, paragraphIndent = -1;
        bool skipOpeningIndent = true;
        QJsonObject normalization;
        int tracking = 0;
        bool smartJustification = false;
        bool hangingPunctuation = false;
        QString ruledLines = "off", ruledShade = "medium", ruledWidth = "column";
        int ruledOffset = 0;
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

    const Draft &draft() const { return current; }

    void setDraft(const Draft &value) { current = value; }

    void restoreDefaults() { current.restoreDefaults(); }

    void setJustificationAvailable(bool available);
    void chooseNormalization(QJsonObject value);
    void openChoice(SettingsPanel &panel, Feature feature, const QString &alignment);
    // Keep the samples for this feature if they already show every choice.
    std::function<void(int)> changed;
    void build(QWidget *content, std::function<void()> openNormalization);
    void bindContent(SettingsCheck &hideNonlinear, SettingsCheck &inpageFootnotes);
    void setCaptions(const Values &values);
    static QString paragraphSpacingLabel(int percent);
    std::function<void(Feature)> requested;

private:
    Draft current;

    void refreshSamples(int unchanged = -1)
    {
        if (changed)
            changed(unchanged);
    }

    ui::DescribedOption *hideNonlinearOption = nullptr;
    ui::DescribedOption *inpageFootnotesOption = nullptr;
    ui::CaptionButton *verticalSpacingButton = nullptr, *justificationButton = nullptr;
    ui::CaptionButton *wordSpacingButton = nullptr, *trackingButton = nullptr,
                      *hangingPunctuationButton = nullptr, *ruledLinesButton = nullptr,
                      *widowsOrphansButton = nullptr;
    ui::CaptionButton *paragraphSpacingButton = nullptr, *beautifierButton = nullptr;
};
} // namespace kobalt::reader
