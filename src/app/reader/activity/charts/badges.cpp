#include "badges.h"
#include "app/reader/activity/activity_style.h"
#include "support/percentage_text.h"
#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QStringList>
#include <QTime>
#include <QtMath>
#include <array>
#include <cmath>

#include "chart_format.h"

namespace kobalt::activity_ui {
namespace chrome = ui::metrics::chrome;
namespace chapters = ui::metrics::chapters;
namespace sizes = ui::metrics::activity;

namespace {
QPainterPath milestoneShape(activity::Milestone::Kind kind, const QRectF &area)
{
    using Kind = activity::Milestone::Kind;
    QPainterPath path;
    const qreal side = qMin(area.width(), area.height());
    const QRectF square(area.center().x() - side / 2, area.center().y() - side / 2, side, side);
    switch (kind) {
    case Kind::Books: {
        const QRectF book(square.center().x() - side * .38, square.top(), side * .76, side);
        path.addRoundedRect(book, side * .06, side * .06);
        break;
    }
    case Kind::Hours:
        path.addEllipse(square);
        break;
    case Kind::Streak: {
        QPolygonF hexagon;
        for (int corner = 0; corner < 6; ++corner) {
            const qreal angle = M_PI / 3 * corner - M_PI / 2;
            hexagon << square.center()
                            + QPointF(std::cos(angle) * side / 2, std::sin(angle) * side / 2);
        }
        hexagon << hexagon.first();
        path.addPolygon(hexagon);
        break;
    }
    case Kind::DaysRead:
        path.addRoundedRect(square.adjusted(side * .05, side * .05, -side * .05, -side * .05),
                            side * .18, side * .18);
        break;
    }
    return path;
}

QString milestoneName(const activity::Milestone &milestone)
{
    using Kind = activity::Milestone::Kind;
    switch (milestone.kind) {
    case Kind::Books:
        return milestone.target == 1 ? strings::get("activity.milestone_first_book")
                                     : strings::get("activity.milestone_books");
    case Kind::Hours:
        return strings::get("activity.milestone_hours");
    case Kind::Streak:
        return strings::get("activity.milestone_streak");
    case Kind::DaysRead:
        return strings::get("activity.milestone_days_read");
    }
    return {};
}
} // namespace

int Badges::columnWidth(const QVector<activity::Milestone> &milestones)
{
    const QFont caption(ui::captionFont(chrome::captionLabelText + ui::px(2)));
    int widest = 0;
    for (const auto &milestone : milestones)
        widest = qMax(widest,
                      ui::interfaceTextWidth(strings::get("activity.progress_of")
                                                     .arg(qMin(milestone.value, milestone.target))
                                                     .arg(milestone.target),
                                             caption));
    return qMax(int(ui::px(150)), widest + ui::px(16));
}

Badges::Badges(QWidget *parent, const QString &name) : QWidget(parent)
{
    setObjectName(name);
    setAccessibleName(strings::get("activity.milestones"));
}

void Badges::setMilestones(const QVector<activity::Milestone> &values, int columnCount, bool names)
{
    columns = columnCount;
    if (milestones.constData() == values.constData() && named == names) {
        update();
        return;
    }
    milestones = values;
    named = names;
    QStringList entries;
    for (const auto &m : milestones) {
        const auto progress =
                strings::get("activity.progress_of").arg(qMin(m.value, m.target)).arg(m.target);
        entries << (named ? chartValue(milestoneName(m), progress) : progress);
    }
    setAccessibleDescription(entries.join(QStringLiteral(". ")));
    update();
}

void Badges::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto ink = ui::labelInk(this);
    const auto paper = palette().color(QPalette::Window);
    const auto note = ui::noteColor(this);
    const int count = milestones.size();
    if (!count || columns <= 0)
        return;
    const auto badgeInk = mix(ink, ui::accentColor(this, ui::ControlIcon::Crown, ink), .60);
    // A ladder wraps before its captions would touch.
    const int columns = qMax(1, qMin(this->columns, width() / columnWidth(milestones)));
    const int rows = (count + columns - 1) / columns;
    // Wrapped rows keep a gap between them, so captions never crowd the
    // shapes below.
    const int rowGap = rows > 1 ? int(sizes::milestoneRowGap) : 0;
    const int cellWidth = width() / columns, cellHeight = (height() - (rows - 1) * rowGap) / rows;
    const QFont caption(ui::captionFont(chrome::captionLabelText + ui::px(2)));
    const int captionHeight = ui::interfaceLineHeight(caption);
    const int lines = named ? 2 : 1;
    const int shape = qMax(ui::px(40),
                           qMin<int>(sizes::badgeSize,
                                     qMin(cellWidth - ui::px(16),
                                          cellHeight - lines * captionHeight - ui::px(24))));
    for (int index = 0; index < count; ++index) {
        const auto &milestone = milestones[index];
        const int column = index % columns, row = index / columns;
        const int top = row * (cellHeight + rowGap)
                + (cellHeight - shape - ui::px(10) - lines * captionHeight) / 2;
        const QRectF area(column * cellWidth + (cellWidth - shape) / 2.0, top, shape, shape);
        const bool reached = milestone.reached();
        const auto path =
                milestoneShape(milestone.kind,
                               area.adjusted(sizes::badgeRule / 2.0, sizes::badgeRule / 2.0,
                                             -sizes::badgeRule / 2.0, -sizes::badgeRule / 2.0));
        if (reached) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(badgeInk);
        } else {
            painter.setPen(QPen(ui::dividerColor(this), sizes::badgeRule, Qt::DashLine));
            painter.setBrush(Qt::NoBrush);
        }
        painter.drawPath(path);
        // The book's spine.
        if (milestone.kind == activity::Milestone::Kind::Books) {
            const qreal x = area.center().x() - shape * .26;
            painter.setPen(
                    QPen(reached ? paper : ui::dividerColor(this), ui::metrics::control::border));
            painter.drawLine(QPointF(x, area.top() + shape * .08),
                             QPointF(x, area.bottom() - shape * .08));
        }
        // The number's ink sits in the middle of the shape; a book's is
        // between its spine and its right edge.
        const auto number = QString::number(milestone.target);
        // Longer numbers get smaller; a book is narrower than the others.
        const bool book = milestone.kind == activity::Milestone::Kind::Books;
        painter.setFont(ui::brandFont(number.size() > 3                   ? shape * 2 / 5
                                              : number.size() > 2 && book ? shape * 2 / 5
                                                                          : shape / 2));
        painter.setPen(reached ? paper : note);
        const qreal shift = book ? shape * .06 : 0;
        ui::drawOpticalText(painter, area.translated(shift, 0), number, true);
        QRect label(column * cellWidth, int(area.bottom()) + ui::px(10), cellWidth, captionHeight);
        painter.setFont(caption);
        painter.setPen(reached ? ink : note);
        if (named) {
            ui::drawInterfaceText(painter, label,
                                  ui::elideInterfaceText(milestoneName(milestone).toUpper(),
                                                         caption, cellWidth - ui::px(8)),
                                  Qt::AlignHCenter | Qt::AlignTop);
            label.translate(0, captionHeight);
        }
        // Reached ones show their progress too, as "1 / 1".
        ui::drawInterfaceText(painter, label,
                              strings::get("activity.progress_of")
                                      .arg(qMin(milestone.value, milestone.target))
                                      .arg(milestone.target),
                              Qt::AlignHCenter | Qt::AlignTop);
    }
}
} // namespace kobalt::activity_ui
