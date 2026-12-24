#pragma once
#include "ui/dialogs/modal_overlay.h"
#include "sync/kosync_schedule.h"
#include <QPointer>
#include <QPair>
#include <QVector>
#include <functional>

class QPushButton;

namespace kobalt::ui {
class DropdownButton;
class RadioList;
} // namespace kobalt::ui

namespace kobalt::reader {
class KosyncWifiTile;
class MomentCheck;

// Zen enters through the mode picker. Sync has separate mode and schedule rows.
class KosyncScheduleSheet final : public ui::ModalOverlay
{
public:
    // What the host platform can do. A moment or choice it lacks is left out.
    struct Features
    {
        bool sleepWake = false;
        bool wifi = false;
    };

    enum class Entry { Zen, Mode, Schedule };
    KosyncScheduleSheet(QWidget *parent, kosync::Mode mode, const kosync::Schedule &schedule,
                        Features features, Entry entry = Entry::Zen);
    ~KosyncScheduleSheet() override;
    void setChoices(kosync::Mode mode, const kosync::Schedule &schedule);
    // Sizes the card for the parent. A short screen pages the rows.
    void fit();
    void dismissIntervals();

    std::function<void(kosync::Mode)> modeChanged;
    std::function<void(const kosync::Schedule &)> scheduleChanged;
    std::function<void()> closed;
    static QString intervalLabel(int minutes);
    // The suffix of the interval's strings and object names.
    static QString intervalKey(int minutes);

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void showIntervals();
    void present();
    void openSchedule(Features features, bool direct);
    void buildSchedule(Features features);
    kosync::Mode mode_;
    kosync::Schedule schedule_;
    ui::RadioList *modes_ = nullptr;
    ui::ActionButton *settings_ = nullptr;
    ui::ModalOverlay *scheduleSheet_ = nullptr;
    ui::DropdownButton *interval_ = nullptr;
    QVector<QPair<MomentCheck *, bool kosync::Schedule::*>> checks_;
    QWidget *wifi_ = nullptr;
    KosyncWifiTile *wait_ = nullptr, *wake_ = nullptr;
    QPointer<ui::ModalOverlay> intervals_;
};
} // namespace kobalt::reader
