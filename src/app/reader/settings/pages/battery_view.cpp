#include "battery_view.h"
#include "app/reader/activity/activity_style.h"
#include "app/reader/activity/charts/chart_format.h"
#include "platform/api/reader_host_services.h"
#include "app/reader/settings/settings_rows.h"
#include "support/percentage_text.h"
#include "support/strings.h"
#include "ui/controls/brand_icon.h"
#include "ui/controls/icons.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include <QAbstractButton>
#include <QHBoxLayout>
#include <QPainter>
#include <QPointer>
#include <QVBoxLayout>
#include <QtMath>
#include <algorithm>
#include <array>

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;
using activity_ui::drawCaption;
using activity_ui::duration;
using activity_ui::hour;
using ui::px;

class BatteryTimeline final : public QAbstractButton
{
public:
    explicit BatteryTimeline(QWidget *parent) : QAbstractButton(parent)
    {
        setObjectName("batteryTimeline");
        setAccessibleName(strings::get("debug.battery_timeline"));
        setFixedHeight(px(344));
    }

    void showPoints(const QVector<BatteryPoint> &values, qint64 now)
    {
        until = now;
        points = values;
        setAccessibleDescription(points.isEmpty() ? strings::get("debug.battery_empty")
                                                  : strings::percentage(points.last().percent));
        update();
    }

private:
    QVector<BatteryPoint> points;
    qint64 until = 0;

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        const auto ink = ui::labelInk(this);
        if (points.isEmpty()) {
            activity_ui::drawText(p, rect(), strings::get("debug.battery_empty"), Qt::AlignCenter,
                                  ui::interfaceFont(chrome::descriptionText), ink);
            return;
        }

        constexpr auto span = 24 * BatteryUsage::hour;
        const auto font = ui::captionFont();
        const int label = ui::interfaceLineHeight(font);
        const int left = chrome::inset + ui::interfaceTextWidth(strings::percentage(100), font)
                + chrome::textGap;
        const int right = width() - chrome::inset;
        const int top = chrome::blockTop;
        const auto now = strings::get("debug.battery_now").toUpper();
        const auto ago = strings::get("debug.battery_ago")
                                 .arg(strings::get("activity.duration_hours").arg(span / hour))
                                 .toUpper();
        const auto widthOf = [&](const QString &s) { return ui::interfaceTextWidth(s, font); };
        const auto onBattery = strings::get("debug.battery_observed").toUpper();
        const auto charging = strings::get("sleep.charging").toUpper();
        const auto sleep = strings::get("debug.battery_sleep").toUpper();
        const int side = px(32);
        const int space = chrome::textGap;
        const int legend =
                widthOf(onBattery) + widthOf(charging) + widthOf(sleep) + 3 * side + 7 * space;
        const int legendLeft = left + widthOf(ago) + space;
        const int legendRight = right - widthOf(now) - space;
        const int extra = legend > legendRight - legendLeft ? qMax(side, label) + space : 0;
        const int bottom = height() - 2 * chrome::blockTop - label - extra;
        const auto accent = ui::accentColor(this, ui::ControlIcon::Graph, ink);
        const auto shade = ui::sectionColor(this);

        int lo = 100, hi = 0;
        for (const auto &point : points) {
            lo = qMin(lo, point.percent);
            hi = qMax(hi, point.percent);
        }
        lo = qMin(90, lo / 10 * 10);
        hi = qMax(lo + 10, (hi + 9) / 10 * 10);
        const auto position = [&](BatteryPoint point) {
            return QPointF(left + double(point.utc - (until - span)) / span * (right - left),
                           bottom - double(point.percent - lo) / (hi - lo) * (bottom - top));
        };
        const auto paper = ui::themeColors(this).paper;
        const auto chargeShade = activity_ui::mix(paper, ink, .35);
        // Use the same endpoints as the line. A charge during sleep keeps
        // the charging fill and the dotted sleep line.
        p.save();
        p.setPen(Qt::NoPen);
        for (int i = 1; i < points.size(); ++i) {
            const auto interval = points[i].preceding;
            const bool charging = points[i - 1].charging;
            if (interval == BatteryPoint::Interval::Unknown
                || (!charging && interval != BatteryPoint::Interval::Sleep))
                continue;
            const auto start = position(points[i - 1]);
            const auto end = position(points[i]);
            const QPointF area[] = { start, end, QPointF(end.x(), bottom),
                                     QPointF(start.x(), bottom) };
            p.setBrush(charging ? chargeShade : shade);
            p.drawConvexPolygon(area, 4);
        }
        p.restore();
        for (int level : { lo, (lo + hi) / 2, hi }) {
            const int y = bottom - (level - lo) * (bottom - top) / (hi - lo);
            p.fillRect(left, y, right - left, ui::metrics::control::border, ui::dividerColor(this));
            drawCaption(p,
                        QRect(chrome::inset, y - label, left - chrome::inset - chrome::textGap,
                              2 * label),
                        strings::percentage(level), Qt::AlignRight | Qt::AlignVCenter, ink);
        }

        // Sleep has known endpoints. USB and missing readings leave a gap.
        for (int i = 1; i < points.size(); ++i) {
            if (points[i].preceding != BatteryPoint::Interval::Sleep)
                continue;
            const auto start = position(points[i - 1]);
            const auto end = position(points[i]);
            const QRect gap(qRound(start.x()), top, qRound(end.x()) - qRound(start.x()),
                            bottom - top);
            const auto elapsed = points[i].utc - points[i - 1].utc;
            const auto time =
                    (elapsed % hour ? duration(elapsed)
                                    : strings::get("activity.duration_hours").arg(elapsed / hour))
                            .toUpper();
            if (gap.width() >= ui::interfaceTextWidth(time, font) + 2 * chrome::textGap) {
                // Inside the bar, clear of the charging icon at its foot. A bar
                // that is too low gets the time just above its line.
                const int foot = chrome::blockTop + (points[i - 1].charging ? px(32) : 0);
                const int inside = qCeil(qMax(start.y(), end.y())) + chrome::textGap;
                const int above = qFloor(qMin(start.y(), end.y())) - chrome::textGap;
                const bool fits = bottom - foot - inside >= label;
                drawCaption(p,
                            fits ? gap.adjusted(0, 0, 0, -foot)
                                 : QRect(gap.left(), qMax(0, above - label), gap.width(), label),
                            time, Qt::AlignHCenter | Qt::AlignBottom, ink);
            }
        }
        p.setRenderHint(QPainter::Antialiasing);
        const QPen line(accent, px(5), Qt::SolidLine, Qt::RoundCap);
        const QPen sleeping(accent, px(4), Qt::DotLine, Qt::RoundCap);
        for (int i = 0; i < points.size(); ++i) {
            const auto here = position(points[i]);
            const auto awake = BatteryPoint::Interval::Awake;
            if (i && points[i].preceding != BatteryPoint::Interval::Unknown) {
                p.setPen(points[i].preceding == awake ? line : sleeping);
                p.drawLine(position(points[i - 1]), here);
            }
            if (!i || i == points.size() - 1 || points[i].preceding != awake
                || points[i + 1].preceding != awake) {
                p.setPen(Qt::NoPen);
                p.setBrush(accent);
                p.drawEllipse(here, px(6), px(6));
            }
        }
        const int bolt = px(38);
        int lastBolt = -bolt;
        for (int i = 0; i + 1 < points.size(); ++i) {
            if (!points[i].charging || points[i + 1].preceding == BatteryPoint::Interval::Unknown)
                continue;
            const auto start = position(points[i]);
            while (i + 1 < points.size() && points[i].charging
                   && points[i + 1].preceding != BatteryPoint::Interval::Unknown)
                ++i;
            const auto end = position(points[i]);
            const int x = qBound(left, qRound((start.x() + end.x() - bolt) / 2), right - bolt);
            if (x < lastBolt + bolt)
                continue;
            lastBolt = x;
            const int y = start.y() + end.y() < top + bottom ? bottom - bolt - px(8) : top + px(8);
            ui::paintOpeningIcon(p, ui::ControlIcon::Lightning, QRectF(x, y, bolt, bolt), ink);
        }
        p.setRenderHint(QPainter::Antialiasing, false);
        const QRect axis(left, bottom + chrome::textGap, right - left, label + chrome::blockTop);
        drawCaption(p, axis, ago, Qt::AlignLeft | Qt::AlignVCenter, ink);
        drawCaption(p, axis, now, Qt::AlignRight | Qt::AlignVCenter, ink);
        int x = ((extra ? width() : legendLeft + legendRight) - legend) / 2;
        const auto legendRow = axis.translated(0, extra);
        const auto key = [&](const QColor &color, const QString &caption) {
            const QRect box(x, legendRow.center().y() - side / 2, side, side);
            const int edge = ui::metrics::control::border;
            p.fillRect(box, chargeShade);
            p.fillRect(box.adjusted(edge, edge, -edge, -edge), color);
            x += side + space;
            drawCaption(p, legendRow.adjusted(x - left, 0, 0, 0), caption,
                        Qt::AlignLeft | Qt::AlignVCenter, ink);
            x += widthOf(caption) + 2 * space;
        };
        key(paper, onBattery);
        key(chargeShade, charging);
        key(shade, sleep);
    }
};

static void paintStore(QPainter &p, const QRectF &bounds, const QColor &ink)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(bounds.topLeft());
    p.scale(bounds.width() / 24, bounds.height() / 24);
    p.setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(3, 7, 18, 14), 2, 2);
    p.drawArc(QRectF(8, 3, 8, 8), 0, 180 * 16);
    p.restore();
}

class BatteryEstimateCell final : public QAbstractButton
{
public:
    BatteryEstimateCell(QWidget *parent, const char *name, const char *key, int days,
                        const BatteryView::Detail &showDetail)
        : QAbstractButton(parent), days(days), period(strings::get(key))
    {
        setObjectName(name);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setText(strings::get("debug.battery_period").arg(period));
        connect(this, &QAbstractButton::clicked, this,
                [this, showDetail] { showDetail({ text(), detail }); });
    }

    QString caption() const { return period; }

    bool setUsage(const BatteryUsage &usage, int percent)
    {
        const auto estimate = usage.estimate(days, percent);
        setVisible(estimate.remaining >= 0);
        if (estimate.remaining < 0) {
            setAccessibleDescription({});
            return false;
        }
        const auto span = [](qint64 ms, bool useDays) {
            if (ms < hour)
                return activity_ui::chartDuration(ms);
            const auto hours = (ms + hour / 2) / hour;
            if (useDays && hours >= 24)
                return strings::get("debug.battery_days").arg(hours / 24).arg(hours % 24);
            return strings::get("debug.battery_hours").arg(hours);
        };
        const auto total = span(estimate.remaining, true);
        const auto drain = strings::percentage(estimate.daily, 1);
        left = strings::get("debug.battery_left").arg(total);
        daily = strings::get("debug.battery_daily").arg(drain);
        QStringList summary{ left };
        if (estimate.readingLeft < 0) {
            reading.clear();
            detail = strings::get("debug.battery_runtime_detail").arg(period, total);
        } else {
            const auto books = span(estimate.readingLeft, false);
            reading = strings::get("debug.battery_reading_left").arg(books);
            summary << reading;
            detail = strings::get("debug.battery_estimate_detail").arg(period, total, books);
        }
        const auto observed = estimate.observed % hour
                ? duration(estimate.observed)
                : strings::get("activity.duration_hours").arg(estimate.observed / hour);
        detail += QStringLiteral("\n\n") + strings::get("debug.battery_reading_detail")
                + QStringLiteral("\n\n")
                + strings::get("debug.battery_observations").arg(observed, drain);
        summary << daily;
        setAccessibleDescription(summary.join(QStringLiteral(" · ")));
        update();
        return true;
    }

private:
    const int days;
    const QString period;
    QString left, reading, daily, detail;

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        if (isDown())
            p.fillRect(rect(), ui::themeColors(this).pressedPaper);
        const int border = ui::metrics::control::border;
        const int gap = chrome::textGap;
        const int h = height() - border;
        p.setPen(ui::labelInk(this));
        const auto line = [&](int center, const QString &value, QFont font) {
            const QRect area(gap, h * center / 100 - h / 8, width() - 2 * gap, h / 4);
            while (font.pixelSize() > px(16) && ui::interfaceTextWidth(value, font) > area.width())
                font.setPixelSize(font.pixelSize() - 1);
            p.setFont(font);
            ui::drawOpticalPrivateText(p, area, value, Qt::AlignHCenter);
        };
        auto primary = ui::interfaceFont(px(42));
        primary.setBold(true);
        line(15, period.toUpper(), ui::captionFont());
        line(reading.isEmpty() ? 50 : 40, left, primary);
        if (!reading.isEmpty())
            line(60, reading, ui::interfaceFont(chrome::descriptionText));
        line(84, daily, ui::captionFont());
        const auto divider = ui::dividerColor(this);
        if (x() > 0)
            p.fillRect(0, 0, border, h, divider);
        p.fillRect(0, h, width(), border, divider);
    }
};

// One notice spans all the periods that are still collecting observations.
class PendingEstimates final : public QLabel
{
public:
    using QLabel::QLabel;

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        const int border = ui::metrics::control::border;
        const int h = height() - border;
        const int gap = chrome::textGap;
        p.setPen(ui::labelInk(this));
        const auto periods = accessibleName();
        if (!periods.isEmpty()) {
            p.fillRect(0, 0, border, h, ui::dividerColor(this));
            p.setFont(ui::captionFont());
            ui::drawOpticalPrivateText(p, QRect(0, h * 15 / 100 - h / 8, width(), h / 4),
                                       periods.toUpper(), Qt::AlignHCenter);
        }
        const int top = periods.isEmpty() ? 0 : h / 4;
        const QRect area(gap, top, width() - 2 * gap, h - top);
        p.setFont(ui::interfaceFont(chrome::descriptionText));
        ui::drawWrappedInterfaceText(p, area,
                                     ui::balancedInterfaceText(text(), p.font(), area.width()),
                                     Qt::AlignCenter);
        p.fillRect(0, h, width(), border, ui::dividerColor(this));
    }
};

class BatteryEstimates final : public QWidget
{
public:
    BatteryEstimates(QWidget *parent, const BatteryView::Detail &showDetail)
        : QWidget(parent),
          cells{ new BatteryEstimateCell(this, "batteryDay", "debug.battery_day", 2, showDetail),
                 new BatteryEstimateCell(this, "batteryWeek", "debug.battery_week", 7, showDetail),
                 new BatteryEstimateCell(this, "batteryMonth", "debug.battery_month", 30,
                                         showDetail) }
    {
        auto *layout = new QHBoxLayout(this);
        layout->setSpacing(0);
        for (auto *cell : cells)
            layout->addWidget(cell, 1);
        waiting = new PendingEstimates(this);
        waiting->setObjectName("batteryEstimateWaiting");
        waiting->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        layout->addWidget(waiting);
    }

    void setUsage(const BatteryUsage &usage, int percent)
    {
        QStringList pending;
        for (auto *cell : cells)
            if (!cell->setUsage(usage, percent))
                pending << cell->caption();
        const bool any = pending.size() < int(cells.size());
        const auto message = strings::get(percent < 0 ? "components.battery_level_unavailable"
                                                      : "debug.battery_estimate_empty");
        waiting->setAccessibleName(any ? pending.join(QStringLiteral(" · ")) : QString());
        waiting->setText(message);
        waiting->setAccessibleDescription(message);
        waiting->update();
        waiting->setVisible(!pending.isEmpty());
        auto *row = static_cast<QHBoxLayout *>(layout());
        row->setStretchFactor(waiting, pending.size());
        row->setContentsMargins(0, any ? px(76) : 0, 0, 0);
        setAccessibleName(any ? strings::get("debug.battery_estimate_intro") : message);
        update();
    }

private:
    std::array<BatteryEstimateCell *, 3> cells;
    PendingEstimates *waiting = nullptr;

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        const int border = ui::metrics::control::border;
        const int h = layout()->contentsMargins().top();
        if (!h)
            return;
        const QRect area(chrome::inset, 0, width() - 2 * chrome::inset, h - border);
        auto font = ui::interfaceFont(chrome::descriptionText);
        const auto intro = accessibleName();
        while (font.pixelSize() > px(16) && ui::interfaceTextWidth(intro, font) > area.width())
            font.setPixelSize(font.pixelSize() - 1);
        p.setFont(font);
        p.setPen(ui::labelInk(this));
        ui::drawOpticalPrivateText(p, area, intro, Qt::AlignHCenter);
        p.fillRect(0, h - border, width(), border, ui::dividerColor(this));
    }
};

static QString drainText(double points)
{
    if (points > 0 && points < .01)
        return strings::get("debug.battery_less_than").arg(strings::percentage(.01, 2));
    if (qAbs(points - qRound64(points)) < .005)
        return strings::percentage(qRound64(points));
    return strings::percentage(points, points < 100 ? 2 : 1);
}

// Both lists share column positions and scale bars to their own largest drop.
class BatteryRow final : public QAbstractButton
{
public:
    using Symbol = std::function<void(QPainter &, const QRectF &, const QColor &)>;
    Symbol symbol;

    BatteryRow(QWidget *parent, const char *name, const char *key, bool headings = false)
        : QAbstractButton(parent), heading(headings)
    {
        setObjectName(name);
        setText(strings::get(key));
        setFixedHeight(
                qMax(px(heading ? 48 : 62),
                     ui::interfaceLineHeight(ui::interfaceFont(chrome::descriptionText)) + px(8)));
        if (heading) {
            time = strings::get("header_footer.field.time").toUpper();
            used = strings::get("debug.battery_used").toUpper();
            rate = strings::get("debug.battery_per_hour").toUpper();
        }
    }

    void setUsage(BatteryUsage::Period value, double peak, bool available)
    {
        const auto missing = QStringLiteral("–");
        elapsed = value.milliseconds;
        time = available && elapsed ? duration(elapsed).toUpper() : missing;
        used = available && value.points > 0 ? drainText(value.points) : missing;
        rate = available && peak >= 0 && value.milliseconds >= hour && value.points >= 2
                ? strings::percentage(double(value.points) * hour / value.milliseconds, 2)
                : missing;
        bar = !available || peak < 0 ? -1. : peak ? double(value.points) / peak : 0.;
        refresh();
    }

    void refresh()
    {
        setAccessibleDescription(time + QStringLiteral(" · ") + used + QStringLiteral(" · ")
                                 + rate);
        update();
    }

private:
    bool heading;
    qint64 elapsed = 0;
    QString time, used, rate;
    double bar = -1;

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        const auto ink = ui::labelInk(this);
        const int inset = chrome::inset;
        const int arrow = px(28);
        const int inner = width() - 2 * inset - arrow - chrome::textGap;
        const int label = inset + inner * 31 / 100;
        const int timeStart = inset + inner * 46 / 100;
        const int timeEnd = inset + inner * 67 / 100;
        const int usedEnd = inset + inner * 81 / 100;
        // Center the visible text and the bars between the row dividers.
        const int contentHeight = height() - ui::metrics::control::border;
        p.setPen(ink);
        const auto cell = [&](int start, int end, const QString &value, bool title = false) {
            auto font = title && !heading ? ui::interfaceFont(chrome::descriptionText)
                                          : ui::captionFont();
            // Keep the percentage sign visible on narrow screens.
            if (!title) {
                while (font.pixelSize() > px(16)
                       && ui::interfaceTextWidth(value, font) > end - start)
                    font.setPixelSize(font.pixelSize() - 1);
            }
            p.setFont(font);
            const QRect area(start, 0, end - start, contentHeight);
            ui::drawOpticalPrivateText(p, area, ui::elideInterfaceText(value, font, area.width()),
                                       title ? Qt::AlignLeft : Qt::AlignRight);
        };
        int titleStart = inset;
        if (symbol) {
            const int side = chrome::selectorIcon;
            symbol(p, QRectF(inset, (contentHeight - side) / 2, side, side), ink);
            titleStart += side + chrome::selectorGap;
        }
        cell(titleStart, bar < 0 ? timeStart : label - chrome::textGap,
             heading ? text().toUpper() : text(), true);
        if (bar >= 0) {
            const int line = px(20);
            const QRect track(label, (contentHeight - line) / 2,
                              timeStart - label - chrome::textGap, line);
            p.fillRect(track, ui::sectionColor(this));
            if (bar > 0)
                p.fillRect(track.left(), track.top(), qMax(px(2), qRound(track.width() * bar)),
                           line, ui::accentColor(this, ui::ControlIcon::Graph, ink));
        }
        const bool compact =
                elapsed && ui::interfaceTextWidth(time, ui::captionFont()) > timeEnd - timeStart;
        cell(timeStart, timeEnd, compact ? activity_ui::shortDuration(elapsed).toUpper() : time);
        cell(timeEnd + chrome::textGap / 2, usedEnd, used);
        cell(usedEnd + chrome::textGap, inset + inner, rate);
        if (!heading)
            ui::paintOpeningIcon(
                    p, ui::ControlIcon::Next,
                    QRectF(width() - inset - arrow, (contentHeight - arrow) / 2, arrow, arrow),
                    ink);
        p.fillRect(0, contentHeight, width(), ui::metrics::control::border, ui::dividerColor(this));
    }
};

using ActivityPeriod = BatteryUsage::Period BatteryUsage::*;

static QString activityDetail(const char *key, ActivityPeriod field, const BatteryReport &report,
                              const BatteryUsage *previous)
{
    const auto summary = [field](const char *name, const BatteryUsage &usage) {
        if (!field)
            return strings::get("debug.battery_period_drop")
                    .arg(strings::get(name), drainText(usage.mixedPoints));
        const auto value = usage.*field;
        const auto time = value.milliseconds < activity_ui::minute
                ? activity_ui::chartDuration(value.milliseconds)
                : activity_ui::compactDuration(value.milliseconds);
        if (!value.points)
            return strings::get(name) + QStringLiteral(" · ") + time;
        return strings::get("debug.battery_period_usage")
                .arg(strings::get(name), drainText(value.points), time);
    };
    auto body = strings::get(key) + QStringLiteral("\n\n")
            + summary(report.unplugged ? "debug.battery_since_unplug" : "debug.battery_since_start",
                      report.current);
    if (previous) {
        if (previous->duration() || previous->used())
            body += QLatin1Char('\n') + summary("debug.battery_previous", *previous);
        auto overall = *previous;
        overall.addTotals(report.session);
        body += QLatin1Char('\n') + summary("debug.battery_overall", overall);
    }
    return body;
}

void BatteryView::build(QWidget *page, Detail showDetail)
{
    page->setObjectName("settingsBatteryOptions");
    auto *rows = new QVBoxLayout(page);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);
    const auto add = [&](QAbstractButton *widget) { rows->addWidget(widget); };
    batteryLevel = settingsRows::section(page, rows, "batteryLevel",
                                         strings::get("debug.battery_timeline"));
    timeline = new BatteryTimeline(page);
    add(timeline);
    QObject::connect(timeline, &QAbstractButton::clicked, page, [this] { refresh(); });
    settingsRows::section(page, rows, "batteryEstimates", strings::get("debug.battery_estimates"));
    estimates = new BatteryEstimates(page, showDetail);
    rows->addWidget(estimates);
    for (auto *group : { &total, &current }) {
        const bool recent = group == &current;
        group->heading = settingsRows::section(
                page, rows, recent ? "batteryCurrent" : "batteryTotal",
                strings::get(recent ? "debug.battery_since_start" : "debug.battery_history"));
        add(new BatteryRow(page, recent ? "batteryColumns" : "batteryTotalColumns",
                           "activity.title", true));
        const auto row = [&](const char *name, const char *key, BatteryRow::Symbol symbol) {
            auto *item = new BatteryRow(page, name, key);
            item->symbol = std::move(symbol);
            add(item);
            return item;
        };
        using Icon = ui::ControlIcon;
        const auto glyph = [](Icon icon) {
            return [icon](QPainter &p, const QRectF &bounds, const QColor &ink) {
                ui::paintOpeningIcon(p, icon, bounds, ink);
            };
        };
        group->reading =
                row(recent ? "batteryReading" : "batteryTotalReading", "app.name",
                    [](QPainter &p, const QRectF &bounds, const QColor &ink) {
                        ui::paintBrandIcon(p, bounds.adjusted(px(4), px(3), -px(4), -px(3)), ink);
                    });
        group->home = row(recent ? "batteryHome" : "batteryTotalHome", "debug.battery_home",
                          glyph(Icon::Home));
        group->builtIn = row(recent ? "batteryBuiltIn" : "batteryTotalBuiltIn",
                             "debug.battery_builtin", glyph(Icon::Dictionary));
        group->store = row(recent ? "batteryStore" : "batteryTotalStore", "debug.battery_store",
                           paintStore);
        group->other = row(recent ? "batteryOther" : "batteryTotalOther", "debug.battery_other",
                           glyph(Icon::More));
        group->standby = row(recent ? "batteryStandby" : "batteryTotalStandby",
                             "debug.battery_standby", glyph(Icon::EyeClosed));
        group->sleep = row(recent ? "batterySleep" : "batteryTotalSleep", "debug.battery_sleep",
                           glyph(Icon::MoonStars));
        group->mixed = row(recent ? "batteryMixed" : "batteryTotalMixed", "debug.battery_mixed",
                           glyph(Icon::Grid));
    }
    // Both lists open the same comparison. The hourly history is device-wide,
    // so only compare activity totals for periods we actually recorded.
    const auto describe = [&](BatteryRow *UsageRows::*row, ActivityPeriod field, const char *key) {
        for (auto *item : { current.*row, total.*row })
            QObject::connect(
                    item, &QAbstractButton::clicked, page, [this, item, field, key, showDetail] {
                        if (!batteryReport)
                            return;
                        showDetail({ item->text(),
                                     activityDetail(key, field, report,
                                                    historyAvailable ? &previous : nullptr) });
                    });
    };
    describe(&UsageRows::reading, &BatteryUsage::reading, "debug.battery_kobalt_detail");
    describe(&UsageRows::home, &BatteryUsage::home, "debug.battery_home_detail");
    describe(&UsageRows::builtIn, &BatteryUsage::builtIn, "debug.battery_builtin_detail");
    describe(&UsageRows::store, &BatteryUsage::store, "debug.battery_store_detail");
    describe(&UsageRows::other, &BatteryUsage::other, "debug.battery_other_detail");
    describe(&UsageRows::standby, &BatteryUsage::standby, "debug.battery_standby_detail");
    describe(&UsageRows::sleep, &BatteryUsage::sleep, "debug.battery_sleep_detail");
    describe(&UsageRows::mixed, nullptr, "debug.battery_mixed_detail");
    rows->addStretch(1);
}

bool BatteryView::startsPage(QWidget *row) const
{
    return row == total.heading || row == current.heading;
}

void BatteryView::fit(int height)
{
    const int header = batteryLevel->height();
    const int columns = qMax(
            px(48), ui::interfaceLineHeight(ui::interfaceFont(chrome::descriptionText)) + px(8));
    const int row = qBound(columns, (height - header - columns) / 8, px(148));
    for (auto *group : { &total, &current })
        for (auto *entry : { group->reading, group->home, group->builtIn, group->store,
                             group->other, group->standby, group->sleep, group->mixed })
            entry->setFixedHeight(row);
    estimates->setFixedHeight(columns + 3 * row);
    timeline->setFixedHeight(qMax(px(280), height - 2 * header - columns - 3 * row));
}

void BatteryView::UsageRows::show(const BatteryUsage &usage, bool available)
{
    struct Entry
    {
        BatteryRow *row;
        BatteryUsage::Period usage;
    };

    std::array<Entry, 6> entries{ { { reading, usage.reading },
                                    { home, usage.home },
                                    { builtIn, usage.builtIn },
                                    { store, usage.store },
                                    { other, usage.other },
                                    { sleep, usage.sleep } } };
    std::stable_sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        return a.usage.points > b.usage.points;
    });
    const double peak = entries.front().usage.points;
    auto *rows = static_cast<QVBoxLayout *>(heading->parentWidget()->layout());
    // Keep the section heading and the column labels above the sorted rows.
    int position = rows->indexOf(heading) + 2;
    for (const auto &entry : entries) {
        const int from = rows->indexOf(entry.row);
        if (from != position)
            rows->insertItem(position, rows->takeAt(from));
        entry.row->setUsage(entry.usage, peak, available);
        ++position;
    }
    // Standby overlaps the ranked rows. Show legacy losses without a rate.
    standby->setUsage(usage.standby, -1, available);
    // A drop across several activities cannot be ranked as a single activity.
    mixed->setUsage({ 0, usage.mixedPoints }, -1, available);
}

void BatteryView::bind(const ReaderDevelopment &services)
{
    detach();
    batteryReport = services.batteryReport;
    batteryHistory = services.batteryHistory;
    if (batteryHistory)
        binding = std::make_unique<QObject>();
}

void BatteryView::detach()
{
    binding.reset();
    report = {};
    batteryReport = {};
    batteryHistory = {};
    previous = {};
    historyAvailable = false;
}

void BatteryView::requestHistory()
{
    if (historyAvailable || !batteryHistory)
        return;
    // A cancelled or failed request can retry on the next tap or visit.
    QPointer<QObject> guard(binding.get());
    batteryHistory([this, guard](bool available, BatteryUsage history) {
        if (!guard || !available || historyAvailable)
            return;
        previous = std::move(history);
        historyAvailable = true;
        if (!timeline->isVisible())
            return;
        // The tap already sampled Nickel. Only a different archive hour
        // requires a fresh report to resolve a possible clock change.
        if (matchesReport())
            showHistory();
        else
            refresh();
    });
}

bool BatteryView::matchesReport() const
{
    return previous.until < 0 || report.session.until < 0
            || previous.until / BatteryUsage::hour == report.session.until / BatteryUsage::hour;
}

void BatteryView::refresh()
{
    if (!timeline || !batteryReport)
        return;
    report = batteryReport();
    // Check the query's actual cutoff. The clock can change in either
    // direction while the worker is reading previous sessions.
    if (historyAvailable && !matchesReport()) {
        historyAvailable = false;
        previous = {};
    }
    requestHistory();
    auto status = report.percent < 0 ? strings::get("components.battery_level_unavailable")
                                     : strings::percentage(report.percent);
    if (report.charging || report.fullyCharged)
        status += QStringLiteral(" · ")
                + strings::get(report.fullyCharged ? "sleep.charged" : "sleep.charging");
    batteryLevel->setCaptions(strings::get("debug.battery_timeline").toUpper(), status.toUpper());
    showHistory();
    const auto &usage = report.current;
    const auto used = usage.used();
    current.heading->setCaptions(
            strings::get(report.unplugged ? "debug.battery_since_unplug"
                                          : "debug.battery_since_start")
                    .toUpper(),
            strings::get("dictionaries.storage_used").arg(drainText(used)).toUpper());
    current.show(usage, true);
}

void BatteryView::showHistory()
{
    timeline->showPoints(report.lastDay(previous.samples), report.session.until);
    auto accumulated = previous;
    if (historyAvailable)
        accumulated.add(report.session);
    estimates->setUsage(accumulated, report.percent);
    const auto charging = historyAvailable ? strings::get("sleep.charging") + QStringLiteral(" · ")
                    + duration(accumulated.chargingMilliseconds)
                                           : strings::get("debug.unknown");
    total.heading->setCaptions(strings::get("debug.battery_history").toUpper(), charging.toUpper());
    total.show(accumulated, historyAvailable);
}
} // namespace kobalt::reader
