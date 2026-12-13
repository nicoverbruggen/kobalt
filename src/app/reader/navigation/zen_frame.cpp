#include "zen_frame.h"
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

ZenFrame::ZenFrame(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    ui::setLook(this, ui::Look().transparent());
}

// How much wider Zen mode's bottom rule is than the regular heavy rule. The
// group's layout adds it outside the tabs.
int ZenFrame::outset()
{
    return qMax(0, int(chrome::zenRule) - int(chrome::heavyRule));
}

bool ZenFrame::setAttached(bool value)
{
    if (attached == value)
        return false;
    attached = value;
    update();
    return true;
}

void ZenFrame::paintBackground(QWidget &bar) const
{
    if (attached) {
        // Square paper under the view's heavy rule, which the frame draws.
        QPainter(&bar).fillRect(bar.rect(), bar.palette().color(QPalette::Window));
        return;
    }
    // The mask leaves the page visible outside the rounded corners.
    QPainter painter(&bar);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillPath(zenOutline(bar.rect()), bar.palette().color(QPalette::Window));
}

void ZenFrame::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    if (attached) {
        // The rule continues the paper's rule below the view. The tabs
        // start below it; dividers close them at both ends, as they
        // separate them.
        const int band = ZenFrame::outset() + int(chrome::heavyRule);
        const int border = ui::metrics::control::border;
        painter.fillRect(0, ZenFrame::outset(), width(), chrome::heavyRule,
                         palette().color(QPalette::WindowText));
        const auto divider = palette().color(QPalette::Mid);
        painter.fillRect(band - border, band, border, height() - band, divider);
        painter.fillRect(width() - band, band, border, height() - band, divider);
        return;
    }
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal rule = chrome::zenRule, radius = chrome::zenCorner;
    const QRectF outer(rect());
    // Paper over each corner square outside the rule's inner curve, so a
    // selected tab keeps the rounded shape. The group's mask clips anything
    // outside the rule.
    const QRectF inner = outer.adjusted(rule, rule, -rule, 0);
    QPainterPath tabs;
    tabs.addRoundedRect(inner.adjusted(0, 0, 0, radius), radius - rule, radius - rule);
    for (const qreal x : { outer.left(), outer.right() - radius }) {
        QPainterPath corner;
        corner.addRect(QRectF(x, outer.top(), radius, radius));
        painter.fillPath(corner.subtracted(tabs), palette().color(QPalette::Window));
    }
    painter.setPen(QPen(palette().color(QPalette::WindowText), rule, Qt::SolidLine, Qt::FlatCap));
    painter.drawPath(openFrame(outer.adjusted(rule / 2, rule / 2, -rule / 2, rule),
                               radius - rule / 2, Qt::BottomEdge));
}
} // namespace kobalt::reader
