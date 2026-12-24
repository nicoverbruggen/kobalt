#include "app/reader/annotations/bookmark_list.h"
#include "assets/assets.h"
#include "support/diagnostics.h"
#include "ui/style/fonts.h"
#include "ui/style/theme.h"
#include "reader_inputs.h"
#include "check.h"
#include <QApplication>
#include <QFile>
#include <QFontInfo>
#include <QFontDatabase>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <cstdio>

void checkCaptionDropdown();

void dismissedContent();
void overlayPanelVisibility();
void featureOverlays();
void checkSearchExcerptFit(bool privateText);
void checkWrappedLineTint();
void checkHalfSpacedFits();
void checkCheckBox();
void checkPrivateTextDrawing();
void checkPreparedOpeningFonts();
void checkFontPreview();
void checkLightSwipeNotice();
void checkPaging();
void checkWidgetTheme(QApplication &app);
void checkModalInput();
void checkBrowserHandoff();
void checkOpening(QApplication &app);
void checkLightGestures();
void checkExitButton(QApplication &app);
void checkBatteryIndicator(QApplication &app);
void checkIcons();
void checkLinkPanel();
void checkChapterContents();
void checkChapterGraph();
void checkActivityCopies();
void checkChoiceScreen(QApplication &app);
void checkInterfaceLabel(QApplication &app);
void checkStepButton(QApplication &app);
void checkDescribedOption(QApplication &app);
void checkWholeLineLabel(QApplication &app);
void checkPopupCard(QApplication &app);
void checkModalOverlay(QApplication &app, const QPalette &originalPalette);
void checkFonts();
void checkPagedText(QApplication &app);
void checkDictionariesPage(QApplication &app);
void checkReadingCard(QApplication &app);
void checkLibraryView(QApplication &app);
void checkSettingsPanel(QApplication &app, QWidget &reader);
void checkDictionaryLayout(QApplication &app, QWidget &reader);
void checkDictionaryPanel(QApplication &app, QWidget &reader);
void checkPanel();
void checkSampleLabel(QApplication &app, QWidget &panel);
void checkButton(QApplication &app, QWidget &panel, const QPalette &originalPalette);
void checkCaptionButton(QApplication &app, const QPalette &originalPalette);
void checkPageScrubber(QApplication &app);
void checkSettingSlider(QApplication &app, QWidget &panel, const QPalette &originalPalette);
void checkFontButton(QWidget &panel, const QPalette &originalPalette);
void checkActionMenu(QApplication &app, const QPalette &originalPalette);

int main(int argc, char **argv)
{
    {
        const QString emoji = QString::fromUtf8("📚");
        const QString ellipsis = QString::fromUtf8("…");
        for (const int limit : { 36, 40 }) {
            const int maximum = limit == 36 ? 36 : 80;
            const QString prefix(limit - 1, 'a');
            const QString tail(81, 'b');
            require(kobalt::elideBookmarkExcerpt(prefix + emoji + tail, limit, maximum)
                            == prefix + ellipsis,
                    "Truncating a bookmark or annotation excerpt split a surrogate pair");
            const QString complete = prefix.mid(1) + emoji;
            require(kobalt::elideBookmarkExcerpt(complete + tail, limit, maximum)
                            == complete + ellipsis,
                    "An excerpt dropped a complete supplementary character");
            require(kobalt::elideBookmarkExcerpt(emoji, limit, maximum) == emoji,
                    "A short excerpt lost its supplementary character");
        }
    }

#ifdef Q_OS_LINUX
    // Noto Sans Math may be installed system-wide. This fixture must begin
    // without it in Qt, then prove the private face is registered on demand.
    // The configuration has no font folders. It keeps fontconfig's rule that
    // names sans-serif as the default family: without a default family, Qt's
    // fixed system font has no family, and rich text with <pre> crashes.
    QTemporaryDir fontEnvironment;
    require(fontEnvironment.isValid(), "Cannot isolate the component font environment");
    const auto fontConfig = fontEnvironment.filePath("fonts.conf");
    QFile config(fontConfig);
    require(config.open(QIODevice::WriteOnly), "Cannot create the component font configuration");
    require(config.write(
                    "<fontconfig><match target=\"pattern\">"
                    "<test qual=\"all\" name=\"family\" compare=\"not_eq\"><string>sans-serif</string></test>"
                    "<test qual=\"all\" name=\"family\" compare=\"not_eq\"><string>serif</string></test>"
                    "<test qual=\"all\" name=\"family\" compare=\"not_eq\"><string>monospace</string></test>"
                    "<edit name=\"family\" mode=\"append_last\"><string>sans-serif</string></edit>"
                    "</match></fontconfig>\n")
                    > 0,
            "Cannot write the component font configuration");
    config.close();
    qputenv("FONTCONFIG_FILE", fontConfig.toUtf8());
#endif
    QApplication app(argc, argv);
    QTemporaryDir diagnosticDirectory;
    require(diagnosticDirectory.isValid(), "Cannot create font diagnostic directory");
    kobalt::initializeDiagnostics(diagnosticDirectory.path());
    // Linux runs this process without system fonts. Give Qt a known face
    // before the opening view initializes the private renderer.
    const auto qtFont = QFontDatabase::addApplicationFontFromData(
            kobalt::test::readerAssets().manifestFontData("IBMPlexSans-Regular.ttf"));
    require(qtFont >= 0, "Cannot register the Qt search excerpt font");
    checkSearchExcerptFit(false);
    QFontDatabase::removeApplicationFont(qtFont);
    {
        // The loading view is built before the whole bundle is verified. A
        // font used before then must not stop the faces registering later.
        const auto early = kobalt::ui::interfaceFont();
        Q_UNUSED(early);
        kobalt::AssetBundle opening(kobalt::test::readerAssets().root(),
                                    QStringLiteral(KOBALT_VERSION));
        require(kobalt::ui::initializeOpeningFonts(opening),
                "Cannot load the opening view's fonts");
        require(QFontInfo(kobalt::ui::interfaceFont()).family() == "IBM Plex Sans"
                        && QFontInfo(kobalt::ui::brandFont(32)).family() == "Instrument Serif",
                "Opening view does not draw in the interface fonts");
    }
    require(kobalt::test::readerAssets().available(),
            "Component assets failed manifest verification");
    bool facesChanged = true;
    require(kobalt::ui::initializeInterfaceFonts(kobalt::test::readerAssets(), &facesChanged),
            "Cannot load verified UI font bytes");
    require(!facesChanged,
            "Full font initialization replaced the opening faces and repaints the loading view");
    require(QFontInfo(kobalt::ui::interfaceFont()).family() == "IBM Plex Sans"
                    && QFontInfo(kobalt::ui::chromeFont()).family() == "IBM Plex Mono"
                    && QFontInfo(kobalt::ui::brandFont(32)).family() == "Instrument Serif",
            "Component font substitution");
    checkPreparedOpeningFonts();
    require(kobalt::ui::initializeInterfaceFonts(kobalt::test::readerAssets()),
            "Cannot restore the component fonts");
    checkCaptionDropdown();
    checkLightGestures();
    dismissedContent();
    overlayPanelVisibility();
    featureOverlays();
    checkSearchExcerptFit(true);
    checkWrappedLineTint();
    checkHalfSpacedFits();
    checkCheckBox();
    checkPrivateTextDrawing();
    checkFontPreview();
    checkLightSwipeNotice();
    checkPaging();
    checkWidgetTheme(app);
    checkModalInput();
    checkBrowserHandoff();
    checkOpening(app);
    checkExitButton(app);
    if (app.arguments().contains("--exit-button-only"))
        return 0;
    checkBatteryIndicator(app);
    checkIcons();
    checkLinkPanel();
    checkChapterContents();
    checkChapterGraph();
    checkActivityCopies();
    checkChoiceScreen(app);
    checkInterfaceLabel(app);
    checkStepButton(app);
    checkDescribedOption(app);
    checkWholeLineLabel(app);
    checkPopupCard(app);
    const auto originalPalette = app.palette();
    checkModalOverlay(app, originalPalette);
    checkFonts();
    checkPagedText(app);
    checkDictionariesPage(app);
    checkReadingCard(app);
    checkLibraryView(app);
    QWidget reader;
    reader.resize(1072, 1448);
    reader.show();
    checkSettingsPanel(app, reader);
    checkDictionaryLayout(app, reader);
    checkDictionaryPanel(app, reader);
    checkPanel();
    QWidget panel;
    new QVBoxLayout(&panel);
    panel.resize(1000, 120);
    panel.show();
    app.processEvents();
    checkSampleLabel(app, panel);
    checkButton(app, panel, originalPalette);
    checkCaptionButton(app, originalPalette);
    checkPageScrubber(app);
    checkSettingSlider(app, panel, originalPalette);
    checkFontButton(panel, originalPalette);
    checkActionMenu(app, originalPalette);
    std::puts(
            "PASS: shared navigation, release-only sliders, continuous picker borders, actions and dark styling");
}
