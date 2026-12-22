#include "ui/dialogs/notice_modal.h"
#include "kosync_notice.h"
#include "ui/controls/icons.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "support/strings.h"
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QStyle>
#include <QVariant>

namespace kobalt::reader {
KosyncNotice::KosyncNotice(QWidget *parent)
    : ui::NoticeModal(
              parent,
              { strings::get("kosync.opening_description"), strings::get("kosync.opening"), {} },
              { strings::get("kosync.cancel_sync"), "kosyncCancel" })
{
    heading = titleLabel();
    auto *header = heading->parentWidget();
    auto *headerRows = static_cast<QVBoxLayout *>(header->layout());
    const int index = headerRows->indexOf(heading);
    headerRows->removeWidget(heading);
    auto *headingRow = new QWidget(header);
    auto *row = new QHBoxLayout(headingRow);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(ui::px(20));
    row->addStretch(1);
    statusIcon = new QLabel(headingRow);
    statusIcon->setObjectName("kosyncStatusIcon");
    const int size = ui::px(48);
    statusIcon->setFixedSize(size, size);
    statusIcon->setPixmap(
            ui::controlIcon(ui::ControlIcon::Sync,
                            ui::darkTheme(this) ? QColor(Qt::white) : QColor(Qt::black))
                    .pixmap(size, size));
    row->addWidget(statusIcon, 0, Qt::AlignVCenter);
    row->addWidget(heading);
    row->addStretch(1);
    headerRows->insertWidget(index, headingRow);
    auto *cancel = primaryButton();
    cancel->setPrimaryAction(false);
    ui::setLook(cancel, ui::Look().bare().strong(false).size(ui::metrics::chrome::labelText));
    // The member timer belongs to the notice, so a check of its children finds it.
    successTimer.setParent(this);
    successTimer.setObjectName("kosyncSuccessTimer");
    successTimer.setSingleShot(true);
    successTimer.setTimerType(Qt::PreciseTimer);
    connect(&successTimer, &QTimer::timeout, this, [this] {
        if (completed)
            completed();
    });
}

void KosyncNotice::complete(const QString &message)
{
    if (successTimer.isActive())
        return;
    heading->setText(strings::get("kosync.completed"));
    descriptionLabel()->setText(message.isEmpty() ? strings::get("kosync.up_to_date") : message);
    const int size = statusIcon->width();
    statusIcon->setPixmap(
            ui::controlIcon(ui::ControlIcon::Check,
                            ui::darkTheme(this) ? QColor(Qt::white) : QColor(Qt::black))
                    .pixmap(size, size));
    primaryButton()->hide();
    dismissed = {};
    fitCard();
    successTimer.start(1500);
}

void KosyncNotice::hideEvent(QHideEvent *event)
{
    // A hidden parent can return while this completed notice still covers it.
    // Only an explicit dismissal cancels the timer.
    if (isHidden())
        successTimer.stop();
    ui::NoticeModal::hideEvent(event);
}
} // namespace kobalt::reader
