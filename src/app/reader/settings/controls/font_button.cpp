#include "font_button.h"
#include "ui/controls/text.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "assets/font_catalog.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/qt_font.h"
#include <QFontInfo>
#include <QtMath>

namespace kobalt::ui {
FontButton::FontButton(QWidget *parent) : DropdownButton(parent)
{
    setProperty("opens_upward", true);
}

void FontButton::setFace(const QString &face)
{
    const auto next = fontSample(face);
    const auto label =
            face.isEmpty() ? strings::get("controls.publisher_default") : fontDisplayName(face);
    if (sample == next && text() == label)
        return;
    sample = next;
    setText(label);
    setAccessibleName(text());
    update();
}

QString FontButton::resolvedFace() const
{
    return needsPrivateText(QStringLiteral("Hox"), sample) ? sample.family()
                                                           : QFontInfo(sample).family();
}
} // namespace kobalt::ui
