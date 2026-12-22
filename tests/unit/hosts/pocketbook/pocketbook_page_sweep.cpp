#include "hosts/pocketbook/qpa/input_queue.h"
#include "hosts/pocketbook/qpa/strip_sweep.h"
#include <QRegion>

using pocketbook::StripSweep;

// The same transform the screen builds when the reader rotates.
static QTransform panelTransform(int angle, QSize logical)
{
    QTransform rotation;
    rotation.rotate(angle);
    const auto extent = rotation.mapRect(QRectF(QPointF(), QSizeF(logical)));
    return rotation * QTransform::fromTranslate(-extent.left(), -extent.top());
}

// InkView widens an update to multiples of 4 pixels before it submits it.
static QRect widened(const QRect &rect)
{
    const int left = rect.left() / 4 * 4;
    const int top = rect.top() / 4 * 4;
    const int right = (rect.left() + rect.width() + 3) / 4 * 4;
    const int bottom = (rect.top() + rect.height() + 3) / 4 * 4;
    return { left, top, right - left, bottom - top };
}

static void checkSweep(QSize panel, int angle, int direction, const QMargins &margins)
{
    const QSize logical = angle % 180 ? panel.transposed() : panel;
    const auto toPanel = panelTransform(angle, logical);
    const QRect page = QRect(QPoint(), logical).marginsRemoved(margins);
    auto sweep = StripSweep::across(page, direction, toPanel);
    if (sweep.area != toPanel.mapRect(page))
        qFatal("The sweep must cover the page on the panel");
    const int count = sweep.count();
    const auto toLogical = toPanel.inverted();
    QRegion covered, submitted;
    int previous = 0;
    for (int i = 0; i < count; ++i) {
        const QRect strip = sweep.next();
        if (strip.isEmpty())
            qFatal("Empty strip");
        if (submitted.intersects(widened(strip)))
            qFatal("Strips overlap after InkView widens them");
        submitted += widened(strip);
        covered += strip;
        const QRect seen = toLogical.mapRect(strip);
        if (seen.top() != page.top() || seen.height() != page.height())
            qFatal("A strip must span the height of the page the reader sees");
        if (i == 0 && (direction > 0 ? seen.right() != page.right() : seen.left() != page.left()))
            qFatal("The sweep starts at the wrong edge");
        if (i > 0 && (direction > 0 ? seen.left() >= previous : seen.left() <= previous))
            qFatal("The sweep moves the wrong way");
        previous = seen.left();
    }
    if (covered != QRegion(sweep.area))
        qFatal("The strips must cover the whole page");
}

// Checks that sweep strips tile the page on every rotation without overlapping,
// and that the firmware step waits for a sweep but not indefinitely.
int main()
{
    for (const QSize panel : { QSize(758, 1024), QSize(1072, 1448), QSize(1264, 1680),
                               QSize(1404, 1872), QSize(128, 128) })
        for (int angle : { 0, 90, 180, 270 })
            for (int direction : { -1, 1 }) {
                checkSweep(panel, angle, direction, {});
                if (panel.width() > 200)
                    checkSweep(panel, angle, direction, { 3, 41, 5, 39 });
            }

    using pocketbook::deferFirmwareStep;
    if (deferFirmwareStep(false, false, 0))
        qFatal("An idle reader must run the firmware step");
    if (!deferFirmwareStep(true, false, 249) || deferFirmwareStep(true, false, 250))
        qFatal("Input defers the firmware step for 250 ms");
    if (!deferFirmwareStep(false, true, 580))
        qFatal("A sweep that starts late must finish before the firmware step");
    if (deferFirmwareStep(true, true, 600))
        qFatal("Repeated page turns must not starve the firmware");
}
