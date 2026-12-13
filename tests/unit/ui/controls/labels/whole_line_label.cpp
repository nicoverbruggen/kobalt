#include "ui/controls/labels/whole_line_label.h"
#include "ui/style/fonts.h"
#include "check.h"
#include <QApplication>
#include <QImage>

void checkWholeLineLabel(QApplication &app)
{
    kobalt::ui::WholeLineLabel excerpt;
    excerpt.setFont(kobalt::ui::interfaceFont());
    {
        auto font = excerpt.font();
        font.setPixelSize(30);
        excerpt.setFont(font);
        auto colors = excerpt.palette();
        colors.setColor(QPalette::Window, Qt::white);
        colors.setColor(QPalette::WindowText, Qt::black);
        excerpt.setPalette(colors);
        excerpt.setAutoFillBackground(true);
    }
    excerpt.resize(400, 106);
    excerpt.setText("<b>MMMM</b><br>MMMM<br>MMMM<br>MMMM");
    excerpt.show();
    app.processEvents();
    const auto excerptImage = excerpt.grab().toImage();
    int excerptInkRows = 0, excerptLines = 0;
    for (int y = 0; y < excerptImage.height(); ++y) {
        bool ink = false;
        for (int x = 0; x < excerptImage.width(); ++x)
            ink |= qGray(excerptImage.pixel(x, y)) < 128;
        if (ink)
            ++excerptInkRows;
        else if (excerptInkRows) {
            require(excerptInkRows >= 20, "Search excerpt clips a text line");
            ++excerptLines;
            excerptInkRows = 0;
        }
    }
    require(excerptLines > 0 && excerptLines < 4 && excerptInkRows == 0,
            "Search excerpt does not end between complete lines");
    excerpt.hide();
}
