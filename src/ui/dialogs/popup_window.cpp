#include "popup_window.h"
#include "ui/style/widget_theme.h"
#include "platform/api/display_refresh.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "support/strings.h"
#include <QPainter>
#include "ui/controls/paging.h"

namespace kobalt::ui {
PopupWindow::PopupWindow(QWidget *source, bool dark)
    : QDialog(source, Qt::Dialog | Qt::FramelessWindowHint)
{
    if (source)
        background = source->grab();
    setWindowModality(Qt::ApplicationModal);
    WidgetTheme::setDark(this, dark);
    const auto colors = readerPalette(palette(), dark, interfacePalette(this));
    setPalette(colors);
    setFont(interfaceFont());
    styleRoot(this);
    overlay = new ModalOverlay(this);
    overlay->show();
}

void PopupWindow::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Window));
    if (!background.isNull())
        painter.drawPixmap(rect(), background);
}
} // namespace kobalt::ui
