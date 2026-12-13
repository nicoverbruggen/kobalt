#include "support/reading_density.h"
#include "app/reader/settings/controls/font_button.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/text.h"
#include "ui/style/theme.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkSampleLabel(QApplication &app, QWidget &panel)
{
    kobalt::ui::SampleLabel sample(&panel);
    sample.optical = true;
    sample.setGeometry(0, 0, 400, 68);
    sample.show();
    {
        auto font = sample.font();
        font.setPixelSize(32);
        sample.setFont(font);
        auto colors = sample.palette();
        colors.setColor(QPalette::Window, Qt::white);
        colors.setColor(QPalette::WindowText, Qt::black);
        sample.setPalette(colors);
        sample.setAutoFillBackground(true);
    }
    {
        sample.ensurePolished();
        const int wordWidth = sample.fontMetrics().boundingRect("Ancizar").width();
        sample.setGeometry(0, 0, wordWidth + 8, 64);
        sample.setAlignment(Qt::AlignCenter);
        sample.setText("Ancizar Serif");
        sample.setWordWrap(false);
        const auto singleLine = sample.grab().toImage();
        sample.setWordWrap(true);
        const auto wrapped = sample.grab().toImage();
        require(wrapped != singleLine, "A multiword font name still used a single elided line");
        int bands = 0;
        bool previous = false;
        for (int y = 0; y < wrapped.height(); ++y) {
            bool ink = false;
            for (int x = 0; x < wrapped.width(); ++x)
                ink |= qGray(wrapped.pixel(x, y)) < 128;
            if (ink && !previous)
                ++bands;
            previous = ink;
        }
        require(bands == 2, "A multiword font name did not paint two complete lines");
        sample.setText(QString(60, 'M'));
        const auto longWord = sample.grab().toImage();
        sample.setWordWrap(false);
        require(sample.grab().toImage() == longWord,
                "An oversized single word wrapped instead of using an ellipsis");
        sample.setText("Libron");
        const auto shortName = sample.grab().toImage();
        sample.setWordWrap(true);
        require(sample.grab().toImage() == shortName,
                "Wrapping changed a short font name's appearance");
        sample.setWordWrap(false);
        sample.setGeometry(0, 0, 400, 68);
    }
    for (const auto *name : { "Libron", "Georgia", "gyp", "ÅÉê" }) {
        sample.setText(QString::fromUtf8(name));
        app.processEvents();
        const auto image = sample.grab().toImage();
        QRect ink;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (qGray(image.pixel(x, y)) < 128)
                    ink = ink.united(QRect(x, y, 1, 1));
        require(!ink.isEmpty() && qAbs(ink.center().y() - sample.rect().center().y()) <= 2,
                "Font sample ink is not centered");
    }
    // The sample changes actual glyph ink, and Bionic modes suppress stored
    // overall weight. Leaving the mode restores the original sample pixels.
    sample.setText("Reading office");
    sample.setFont(kobalt::ui::fontSample("Libron"));
    const auto normalSample = sample.grab().toImage();
    auto inkAmount = [](const QImage &image) {
        double total = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                total += (255 - qGray(image.pixel(x, y))) / 255.0;
        return total;
    };
    sample.setAppearance({ 8, "off" });
    const auto heavierSample = sample.grab().toImage();
    require(inkAmount(heavierSample) > inkAmount(normalSample) * 1.08,
            "Weight did not thicken the font preview");
    for (const auto *mode : { "bold" }) {
        sample.setAppearance({ 0, mode });
        const auto emphasized = sample.grab().toImage();
        require(emphasized != normalSample && inkAmount(emphasized) > inkAmount(normalSample),
                "Bionic mode did not emphasize the font preview");
        sample.setAppearance({ 8, mode });
        require(sample.grab().toImage() == emphasized,
                "Bionic font preview stacked stored weight on its prefixes");
    }
    sample.setAppearance({ 0, "off" });
    require(sample.grab().toImage() == normalSample, "Font preview did not restore normal ink");
    const auto prefixes =
            kobalt::ui::samplePrefixes(QString::fromUtf8("Reading αλφα שלום a\xcc\x81"));
    require((prefixes == QVector<QPair<int, int>>{ { 0, 4 }, { 8, 2 }, { 13, 2 }, { 18, 2 } }),
            "Sample prefixes lost Unicode letters or combining marks");
    for (const auto *word :
         { u8"abⱠcd", u8"abᴫcd", u8"abꞳcd", u8"abᲀcd", u8"ＡＢＣＤＥ", u8"ab\U0001df00cd" }) {
        const auto text = QString::fromUtf8(word);
        const auto letter = text.toUcs4().at(2);
        // Qt5's Unicode tables predate some letters supported by the engine.
        if (!QChar::isLetter(letter))
            continue;
        const auto prefix = kobalt::ui::samplePrefixes(text);
        const int length = letter > 0xffff ? 4 : 3;
        require((prefix == QVector<QPair<int, int>>{ { 0, length } }),
                "An extended Latin or Cyrillic letter split a font-preview prefix");
    }
    require(kobalt::ui::samplePrefixes(QString::fromUtf8("العربية 中文 한국어")).isEmpty(),
            "Sample emphasis changed contextual or unsegmented scripts");
    require((kobalt::ui::samplePrefixes(QString::fromUtf8("rea\xc2\xad"
                                                          "d"))
             == QVector<QPair<int, int>>{ { 0, 2 } }),
            "Soft hyphen changed the sample prefix");
    sample.hide();
}
