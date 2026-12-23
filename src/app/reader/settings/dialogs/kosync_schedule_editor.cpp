#include "kosync_schedule_editor.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/dropdown_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/segmented_row.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "support/strings.h"
#include <QEvent>
#include <QAbstractButton>
#include <QMouseEvent>
#include <QHBoxLayout>
#include <QPainter>
#include <QVBoxLayout>
#include <memory>

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace chrome = metrics::chrome;
using ui::px;

KosyncScheduleEditor::~KosyncScheduleEditor()
{
    dismiss();
}

void KosyncScheduleEditor::open(QWidget *parent, kosync::Mode mode,
                                const kosync::Schedule &schedule,
                                KosyncScheduleSheet::Features features,
                                KosyncScheduleSheet::Entry entry)
{
    if (sheet_)
        return;
    auto *sheet = new KosyncScheduleSheet(parent, mode, schedule, features, entry);
    sheet_ = sheet;
    features_ = features;
    sheet->closed = [this] { dismiss(); };
    sheet->modeChanged = modeChanged;
    sheet->scheduleChanged = scheduleChanged;
    sheet->show();
    sheet->raise();
    sheet->fit();
}

void KosyncScheduleEditor::setChoices(kosync::Mode mode, const kosync::Schedule &schedule)
{
    if (sheet_)
        sheet_->setChoices(mode, schedule);
}

void KosyncScheduleEditor::setFeatures(KosyncScheduleSheet::Features features)
{
    if (sheet_ && (features.sleepWake != features_.sleepWake || features.wifi != features_.wifi))
        dismiss();
}

void KosyncScheduleEditor::dismiss()
{
    if (!sheet_)
        return;
    auto *sheet = sheet_.data();
    sheet_ = nullptr;
    sheet->dismissIntervals();
    sheet->hide();
    sheet->deleteLater();
}
} // namespace kobalt::reader
