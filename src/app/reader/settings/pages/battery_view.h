#pragma once
#include "platform/api/battery_usage.h"
#include <QObject>
#include <functional>
#include <memory>

class QWidget;

namespace kobalt {
struct ReaderDevelopment;

namespace ui {
class ListHeader;
}

namespace reader {
class BatteryTimeline;
class BatteryEstimates;
class BatteryRow;

class BatteryView
{
public:
    struct Notice
    {
        QString title, description;
    };

    using Detail = std::function<void(const Notice &)>;

    void build(QWidget *page, Detail showDetail);
    void bind(const ReaderDevelopment &services);
    void detach();
    bool startsPage(QWidget *row) const;
    void fit(int height);
    void refresh();

private:
    struct UsageRows
    {
        ui::ListHeader *heading = nullptr;
        BatteryRow *reading = nullptr, *home = nullptr, *builtIn = nullptr, *store = nullptr,
                   *other = nullptr, *standby = nullptr, *sleep = nullptr, *mixed = nullptr;
        void show(const BatteryUsage &usage, bool available);
    };

    UsageRows current, total;
    ui::ListHeader *batteryLevel = nullptr;
    BatteryTimeline *timeline = nullptr;
    BatteryEstimates *estimates = nullptr;
    std::function<BatteryReport()> batteryReport;
    BatteryHistoryReader batteryHistory;
    BatteryReport report;
    BatteryUsage previous;
    bool historyAvailable = false;
    std::unique_ptr<QObject> binding;
    void requestHistory();
    bool matchesReport() const;
    void showHistory();
};
} // namespace reader
} // namespace kobalt
