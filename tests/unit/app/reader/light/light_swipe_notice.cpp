#include "support/reading_density.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/text.h"
#include "app/reader/light/light_swipe_notice.h"
#include "ui/dialogs/popup_card.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/popup_window.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "ui/style/qt_font.h"
#include "support/percentage_text.h"
#include "ui/style/fonts.h"
#include <QLabel>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkLightSwipeNotice()
{
    {
        using namespace kobalt::ui;
        QWidget host;
        styleRoot(&host);
        Button button("Theme", &host);
        LightSwipeNotice notice(&host);
        auto *caption = notice.findChild<QLabel *>("lightSwipeCaption");
        require(caption, "Swipe notice has no caption");
        // Replay the same widgets in both directions. Platform gray roles must
        // not leak into either looks or custom painting after a theme change.
        for (bool dark : { false, true, false, true }) {
            kobalt::ui::WidgetTheme::setDark(&host, dark);
            const auto theme = themeColors(dark);
            QPalette base;
            for (const auto group : { QPalette::Active, QPalette::Inactive, QPalette::Disabled })
                for (const auto role :
                     { QPalette::Light, QPalette::Dark, QPalette::Mid, QPalette::Midlight })
                    base.setColor(group, role, Qt::magenta);
            const auto colors = readerPalette(base, dark);
            applyReaderPalette(&host, colors);
            setLook(&button, Look().inked(Tone::Ink).filled(Tone::Paper));
            applyReaderPalette(&button, colors);
            for (const auto &entry : { qMakePair(QPalette::Window, theme.paper),
                                       qMakePair(QPalette::WindowText, theme.ink),
                                       qMakePair(QPalette::Highlight, theme.ink),
                                       qMakePair(QPalette::HighlightedText, theme.paper),
                                       qMakePair(QPalette::Mid, theme.disabledInk),
                                       qMakePair(QPalette::Midlight, theme.pressedPaper),
                                       qMakePair(QPalette::Light, theme.divider),
                                       qMakePair(QPalette::Dark, theme.outline) })
                for (const auto group :
                     { QPalette::Active, QPalette::Inactive, QPalette::Disabled }) {
                    // A disabled button's text takes the disabled label ink.
                    const bool disabledText =
                            group == QPalette::Disabled && entry.first == QPalette::WindowText;
                    require(button.palette().color(group, entry.first)
                                    == (disabledText ? theme.disabledLabel : entry.second),
                            "Styled widget retained a platform color instead of the fixed theme");
                }
#if QT_VERSION >= QT_VERSION_CHECK(5, 12, 0)
            require(button.palette().color(QPalette::PlaceholderText) == theme.secondaryInk,
                    "Placeholder text retained the platform color");
#endif
            QLabel sample(&host);
            for (const auto &entry :
                 { qMakePair(Tone::Ink, theme.ink), qMakePair(Tone::Paper, theme.paper),
                   qMakePair(Tone::Disabled, theme.disabledInk),
                   qMakePair(Tone::DisabledLabel, theme.disabledLabel),
                   qMakePair(Tone::Pressed, theme.pressedPaper),
                   qMakePair(Tone::Divider, theme.divider), qMakePair(Tone::Outline, theme.outline),
                   qMakePair(Tone::Note, theme.secondaryInk),
                   // Captions and notes use plain ink in light.
                   qMakePair(Tone::Caption, dark ? theme.secondaryInk : theme.ink) })
                require(toneColor(&sample, entry.first) == entry.second,
                        "Look tones and theme colors disagree");
            applyReaderPalette(caption, colors);
            require(caption->palette().color(QPalette::WindowText) == theme.swipeCaptionInk,
                    "Theme replay left the swipe caption in its previous theme");
            require(theme.swipeCaptionInk == QColor(dark ? "#aaaaaa" : "#666666")
                            && theme.lightHintPaper == QColor(dark ? "#222222" : "#e6e6e6")
                            && theme.sleepPaper == QColor(dark ? "#202020" : "#ffffff")
                            && theme.overviewPaper == QColor(dark ? "#242424" : "#f1f1f1")
                            && theme.openingTrack == QColor(dark ? "#2c2c2c" : "#d3d3d3")
                            && theme.modalFade.alpha() == 90
                            && theme.modalPattern
                                    == QColor(dark ? 170 : 85, dark ? 170 : 85, dark ? 170 : 85,
                                              150)
                            && theme.sleepDim == QColor(0, 0, 0, 40),
                    "Theme flattened an intentional surface or caption color");
        }
        QLabel rule(&host);
        for (bool dark : { false, true }) {
            kobalt::ui::WidgetTheme::setDark(&host, dark);
            host.setProperty("kobalt_palette", QStringLiteral("sepia"));
            const ThemeColors theme = themeColors(dark, "sepia");
            for (bool softer : { false, true, false }) {
                host.setProperty(softerDividersProperty, softer);
                const auto line = dividerColor(&rule);
                const int contrast = qAbs(qGray(line.rgb()) - qGray(theme.paper.rgb()));
                const int standard = qAbs(qGray(theme.divider.rgb()) - qGray(theme.paper.rgb()));
                require(softer ? contrast > 0 && contrast < standard : line == theme.divider,
                        "Divider contrast did not follow the preference");
                const auto colors = readerPalette({}, dark, "sepia", softer);
                require(colors.color(QPalette::Light) == line
                                && colors.color(QPalette::WindowText) == theme.ink
                                && colors.color(QPalette::Dark) == theme.outline,
                        "A softer divider changed a color outside the separator role");
                require(toneColor(&rule, Tone::Divider) == line,
                        "The divider tone did not follow the preference");
            }
        }
        host.setProperty("kobalt_palette", QVariant());
        // A look names the interface face, so a restyle follows a new one.
        QLabel sample(&host);
        require(ownLook(&sample) == Look(), "An unset widget look has no overrides");
        const auto sampleLook = Look().typeface(Face::Interface);
        setLook(&sample, sampleLook);
        require(ownLook(&sample) == sampleLook, "The widget lost its explicit look");
        for (const auto &family : { QString(), QStringLiteral("Kobalt Test Face"), QString() }) {
            setInterfaceFontFamily(family);
            restyle(&sample);
            require(sample.font().family() == interfaceFont().family(),
                    "A restyled look kept the previous interface font");
        }
    }
    {
        QWidget host;
        host.resize(1264, 1680);
        kobalt::ui::LightSwipeNotice notice(&host);
        notice.centerIn(host.size());
        notice.show();
        require(notice.testAttribute(Qt::WA_TransparentForMouseEvents),
                "Light indicator intercepts swipe input");
        auto *value = notice.findChild<QLabel *>("lightSwipeValue");
        auto *caption = notice.findChild<QLabel *>("lightSwipeCaption");
        for (bool warm : { false, true })
            for (int percent : { 0, 30, 50, 80, 100 }) {
                notice.setLevel(warm, percent);
                require(value->text() == QString::number(percent) + '%',
                        "Light indicator percentage differs from the service");
                require(caption->text()
                                == kobalt::strings::get(warm ? "light_panel.warmth"
                                                             : "light_panel.brightness")
                                           .toUpper(),
                        "Light indicator names the wrong control");
                require(notice.rect().contains(value->geometry())
                                && notice.rect().contains(caption->geometry()),
                        "Light indicator labels exceed the card");
                const auto image = notice.grab().toImage();
                const int middleX = image.width() / 2, middleY = image.height() / 2;
                const auto ink = notice.palette().color(QPalette::WindowText);
                for (int offset = 0; offset < int(kobalt::ui::metrics::chrome::heavyRule); ++offset)
                    require(image.pixel(offset, middleY) == ink.rgba()
                                    && image.pixel(image.width() - 1 - offset, middleY)
                                            == ink.rgba()
                                    && image.pixel(middleX, offset) == ink.rgba()
                                    && image.pixel(middleX, image.height() - 1 - offset)
                                            == ink.rgba(),
                            "Light indicator is missing its heavy border on an edge");
            }
        notice.setLevel(false, -1);
        require(value->text() == "0%", "Light indicator does not clamp low values");
        notice.setLevel(true, 120);
        require(value->text() == "100%", "Light indicator does not clamp high values");
        notice.centerIn(QSize(1680, 1264));
        require(notice.geometry().center() == QRect(0, 0, 1680, 1264).center(),
                "Light indicator is off center in landscape");
    }
}
