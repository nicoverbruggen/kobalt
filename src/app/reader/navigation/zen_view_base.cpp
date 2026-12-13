#include "zen_view_base.h"
#include "navigation_zen.h"
#include "navigation.h"
#include "support/percentage_text.h"
#include "support/strings.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/theme.h"
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QStringList>
#include <QVariant>
#include <QtMath>
#include "zen_geometry.h"

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;
using namespace zenGeometry;

ZenViewBase::ZenViewBase(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    hide();
}

void ZenViewBase::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Window));
    ui::paintEdges(painter, rect(), Qt::TopEdge, palette().color(QPalette::WindowText),
                   chrome::heavyRule);
}

void ZenViewBase::place(QSize size, int end, QWidget *lowerEdge)
{
    // The view fills the screen, so no page text shows beside the
    // bottom group. Stack the paper only when it appears: restacking
    // repaints it.
    setGeometry(0, end, size.width(), size.height() - end);
    if (isHidden()) {
        stackUnder(lowerEdge);
        show();
    }
}
} // namespace kobalt::reader
