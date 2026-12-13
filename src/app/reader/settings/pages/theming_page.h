#pragma once
#include "app/reader/settings/interface_style.h"
#include <QStringList>
#include <QVector>
#include <functional>

class QWidget;
class QFont;

namespace kobalt::ui {
class CaptionButton;
class DescribedOption;
class RadioList;
} // namespace kobalt::ui

namespace kobalt::reader {
struct SettingsCheck;

class ThemingPage
{
public:
    ThemingPage() = default;
    ThemingPage(const ThemingPage &) = delete;
    ThemingPage &operator=(const ThemingPage &) = delete;

    enum class Row {
        Icons,
        IconColor,
        Palette,
        UiFont,
        MonoFont,
        UiWeight,
        HeaderFooterFont,
        HeaderFooterWeight,
        DictionaryFont,
        DictionarySize,
        DictionaryAlignment,
        TextSize
    };
    enum class ThemeChoice { Icons, IconColor, Palette };

    struct Display
    {
        bool colorDisplay, colorSchemes;
        ReaderBrand brand;
    };

    struct Fonts
    {
        QString mainFace, monoFace, stripFace, dictionaryFace, bookFace;
        int dictionarySize;
        QString dictionaryAlignment;
        int uiWeight, stripWeight;
    };

    void build(QWidget *page, bool colorDisplay, bool colorSchemes);
    void bindOptions(SettingsCheck &hideTabLabels, SettingsCheck &softerDividers, bool phone);
    std::function<void(Row)> requested;
    void setTextSizeCaption(const QString &caption);
    QWidget *textSizeAnchor() const;
    int groupBottom(const QWidget *row, int bottom) const;
    void setTheme(const InterfaceStyle &style, Display display);
    void showFonts(const Fonts &fonts,
                   const std::function<void(ui::CaptionButton *, const QString &)> &sample);

    static QString dictionaryAlignmentLabel(const QString &alignment);
    static QString dictionaryFontSizeLabel(int percent, bool compact = false);
    static void populateThemes(ui::RadioList *choices, const QString &name, const QStringList &ids,
                               ThemeChoice kind, const InterfaceStyle &style, Display display);
    static void populateWeights(ui::RadioList *choices, const QString &name,
                                const QVector<int> &weights, bool headerFooter,
                                const QFont &sampleFont, int base);

private:
    void setTextWeights(int uiWeight, int headerFooterWeight);

    QWidget *content = nullptr;
    ui::DescribedOption *hideTabLabelsOption = nullptr, *softerDividersOption = nullptr;
    ui::CaptionButton *iconThemeButton = nullptr, *iconColorButton = nullptr,
                      *paletteButton = nullptr;
    ui::CaptionButton *textSizeButton = nullptr, *uiFontButton = nullptr,
                      *uiMonoFontButton = nullptr, *uiWeightButton = nullptr,
                      *headerFooterFontButton = nullptr, *headerFooterWeightButton = nullptr;
    ui::CaptionButton *dictionaryFontButton = nullptr, *dictionaryFontSizeButton = nullptr,
                      *dictionaryAlignmentButton = nullptr;
};
} // namespace kobalt::reader
