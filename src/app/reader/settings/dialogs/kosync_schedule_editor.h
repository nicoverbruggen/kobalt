#pragma once
#include "ui/dialogs/modal_overlay.h"
#include "sync/kosync_schedule.h"
#include <QPointer>
#include <QPair>
#include <QVector>
#include <functional>

class QLabel;
class QPushButton;

namespace kobalt::ui {
class DropdownButton;
}

#include "kosync_schedule_sheet.h"

namespace kobalt::reader {
// Zen and the Sync page share one open schedule and its save callbacks.
class KosyncScheduleEditor final : public QObject
{
public:
    ~KosyncScheduleEditor() override;
    void open(QWidget *parent, bool automatic, const kosync::Schedule &schedule,
              KosyncScheduleSheet::Features features);
    void setChoices(bool automatic, const kosync::Schedule &schedule);
    void setFeatures(KosyncScheduleSheet::Features features);
    void dismiss();
    std::function<void(bool)> automaticChanged;
    std::function<void(const kosync::Schedule &)> scheduleChanged;

private:
    QPointer<KosyncScheduleSheet> sheet_;
    KosyncScheduleSheet::Features features_;
};
} // namespace kobalt::reader
