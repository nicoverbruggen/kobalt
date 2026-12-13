#include "ui/controls/rows/list_header.h"
#include <QCheckBox>
#include "ui/controls/options/described_option.h"
#include "zen_page.h"
#include "app/reader/settings/settings_rows.h"
#include "app/about/about_page.h"
#include "support/strings.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/panel.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include <QHideEvent>
#include <QPainter>
#include <QTimer>
#include <QVBoxLayout>
#include <utility>

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;
using settingsRows::section;
using ui::listAction;

// Leaves Zen mode only after a held press. While held, it inverts and fills
// three steps, one update each, so an e-ink panel sees no animation. Letting
// go early clears the steps.
class ZenPage::HoldButton final : public QPushButton
{
public:
    HoldButton(const QString &label, const QString &holding, QWidget *parent)
        : QPushButton(label, parent), idleLabel(label), holdingLabel(holding)
    {
        setFocusPolicy(Qt::StrongFocus);
        setAccessibleName(label);
        timer.setSingleShot(false);
        connect(&timer, &QTimer::timeout, this, [this] { advance(); });
        connect(this, &QPushButton::pressed, this, [this] {
            setStep(0);
            timer.start(interval);
            update();
        });
        connect(this, &QPushButton::released, this, [this] { cancel(); });
    }

    static constexpr int steps = 3;
    int interval = 500;

    int currentStep() const { return step; }

    std::function<void()> held;

    // In the heading the button is a cell like the close cell: a rule on its
    // left instead of a heavy frame.
    void setCell(bool value)
    {
        cell = value;
        // A restyle applies the look's height again. Keep the height here so
        // the button still leaves room for the heading's bottom rule.
        const int height = chrome::actionHeight - (cell ? int(chrome::heavyRule) : 0);
        ui::setLook(this, ui::Look().fixedHeight(height).unedged().padded(0));
        update();
    }

    int cellWidth() const
    {
        const auto font = ui::interfaceFont(chrome::labelText);
        return qMax(ui::interfaceTextWidth(idleLabel, font),
                    ui::interfaceTextWidth(holdingLabel, font))
                + chrome::cellIcon + ui::px(16) + 2 * chrome::inset;
    }

    // Called when the steps change, so the note below can follow.
    std::function<void(int)> stepChanged;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const bool down = isDown() || step > 0;
        const auto paper = palette().color(QPalette::Window);
        const auto ink = palette().color(QPalette::WindowText);
        painter.fillRect(rect(), down ? ink : paper);
        if (cell)
            ui::paintEdges(painter, rect(), Qt::LeftEdge, palette().color(QPalette::Mid));
        else
            ui::paintEdges(painter, rect(),
                           ui::Edges(Qt::LeftEdge) | Qt::TopEdge | Qt::RightEdge | Qt::BottomEdge,
                           ink, chrome::heavyRule);
        const auto color = down ? paper : ink;
        const auto font = ui::interfaceFont(chrome::labelText);
        const QString label = down ? holdingLabel : idleLabel;
        const int icon = chrome::cellIcon, gap = ui::px(16);
        const int textWidth = ui::interfaceTextWidth(label, font);
        const int stepWidth = ui::px(64), stepHeight = ui::px(10), stepGap = ui::px(10);
        const int labelHeight = qMax(icon, QFontMetrics(font).height());
        const int block = labelHeight + ui::px(14) + stepHeight;
        const int top = (height() - block) / 2;
        int x = (width() - icon - gap - textWidth) / 2;
        ui::controlIcon(ui::ControlIcon::Lock, color)
                .paint(&painter, QRect(x, top + (labelHeight - icon) / 2, icon, icon));
        painter.setPen(color);
        painter.setFont(font);
        ui::drawInterfaceText(painter,
                              QRect(x + icon + gap, top, textWidth + ui::px(4), labelHeight), label,
                              Qt::AlignLeft | Qt::AlignVCenter);
        const int stepsLeft = (width() - steps * stepWidth - (steps - 1) * stepGap) / 2;
        const int stepsTop = top + labelHeight + ui::px(14);
        for (int index = 0; index < steps; ++index) {
            const QRect box(stepsLeft + index * (stepWidth + stepGap), stepsTop, stepWidth,
                            stepHeight);
            if (index < step)
                painter.fillRect(box, color);
            else
                ui::paintEdges(painter, box,
                               ui::Edges(Qt::LeftEdge) | Qt::TopEdge | Qt::RightEdge
                                       | Qt::BottomEdge,
                               color);
        }
    }

    // A press that ends without a release, because Settings was hidden or
    // the button moved between the heading and the bar, must not leave Zen
    // mode later.
    void hideEvent(QHideEvent *event) override
    {
        cancel();
        QPushButton::hideEvent(event);
    }

    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::ParentChange)
            cancel();
        return QPushButton::event(event);
    }

private:
    void cancel()
    {
        timer.stop();
        setDown(false);
        setStep(0);
        update();
    }

    void setStep(int next)
    {
        if (step == next)
            return;
        step = next;
        if (stepChanged)
            stepChanged(step);
        update();
    }

    void advance()
    {
        setStep(step + 1);
        if (step < steps)
            return;
        timer.stop();
        if (held)
            held();
        // The next time Zen mode opens Settings, the button starts empty.
        setStep(0);
    }

    QString idleLabel, holdingLabel;
    QTimer timer;
    int step = 0;
    bool cell = false;
};

int ZenPage::holdStep(const QWidget *button)
{
    const auto *leave = dynamic_cast<const HoldButton *>(button);
    return leave ? leave->currentStep() : -1;
}

bool ZenPage::setHoldInterval(QWidget *button, int milliseconds)
{
    auto *leave = dynamic_cast<HoldButton *>(button);
    if (!leave || milliseconds <= 0)
        return false;
    leave->interval = milliseconds;
    return true;
}

void ZenPage::build(QWidget *content, QWidget *column, QBoxLayout *heading, QWidget *close,
                    const std::function<void(QWidget *)> &widgetCreated)
{
    page = content;
    headingLayout = heading;
    closeButton = close;
    // Zen mode marks its settings page as the reading menu marks its status
    // line: the section heading caption, inverted to paper on an ink block.
    markBox = new QWidget(closeButton->parentWidget());
    auto *markRows = new QHBoxLayout(markBox);
    markRows->setContentsMargins(0, 0, chrome::inset, 0);
    auto *zenMark = ui::makeZenMark(markBox, "settingsZenMark");
    markRows->addWidget(zenMark, 0, Qt::AlignVCenter);
    markBox->hide();
    headingLayout->insertWidget(headingLayout->indexOf(closeButton), markBox);
    // The way out of Zen mode sits on the bottom edge, where the tabs are.
    leaveBar = new ui::Panel(column, Qt::TopEdge);
    leaveBar->setObjectName("settingsZenLeaveBar");
    leaveBar->setEdgeWidth(chrome::heavyRule);
    leaveLayout = new QVBoxLayout(leaveBar);
    leaveLayout->setContentsMargins(chrome::inset, chrome::heavyRule + ui::px(24), chrome::inset,
                                    ui::px(24));
    leaveLayout->setSpacing(ui::px(12));
    leave = new HoldButton(strings::get("settings.zen_leave"),
                           strings::get("settings.zen_leave_holding"), leaveBar);
    leave->setObjectName("settingsZenLeave");
    leave->setCell(false);
    leaveLayout->addWidget(leave);
    auto *leaveNote = new ui::InterfaceLabel(strings::get("settings.zen_leave_note"), leaveBar);
    leaveNote->setObjectName("settingsZenLeaveNote");
    leaveNote->setAlignment(Qt::AlignCenter);
    leaveNote->setWordWrap(true);
    ui::setTreeLook(leaveNote, ui::looks::font(chrome::descriptionText).slanted().transparent());
    leaveLayout->addWidget(leaveNote);
    leave->stepChanged = [leaveNote](int step) {
        leaveNote->setText(
                strings::get(step > 0 ? "settings.zen_leave_release" : "settings.zen_leave_note"));
    };
    leave->held = [this] {
        if (actions.leaveRequested)
            actions.leaveRequested();
    };
    column->layout()->addWidget(leaveBar);
    leaveBar->hide();
    if (widgetCreated) {
        widgetCreated(markBox);
        widgetCreated(leaveBar);
    }
    page->setObjectName("settingsZenSettings");
    auto *rows = new QVBoxLayout(page);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);
    section(page, rows, "settingsZenDisplayHeading", strings::get("settings.display"));
    darkOption = settingsRows::settingsOption(page, "settingsZenDarkMode",
                                              strings::get("settings.dark_mode"),
                                              strings::get("settings.dark_mode_subtitle"));
    darkOption->setLeadingIcon(ui::ControlIcon::Moon);
    rows->addWidget(darkOption);
    QObject::connect(darkOption, &QCheckBox::clicked, darkOption, [this](bool on) {
        if (actions.darkChanged)
            actions.darkChanged(on);
    });
    lightButton =
            listAction(page, rows, "settingsZenLight", strings::get("settings.zen_light"), [this] {
                if (actions.lightRequested)
                    actions.lightRequested();
            });
    syncSection = section(page, rows, "settingsZenSyncHeading", strings::get("kosync.title"));
    syncButton = listAction(
            page, rows, "settingsZenSyncNow", strings::get("kosync.sync_now"),
            [this] {
                if (syncRequested)
                    syncRequested();
            },
            true);
    automaticButton = listAction(page, rows, "settingsZenAutomaticSync",
                                 strings::get("kosync.automatic"), [this] {
                                     if (scheduleRequested)
                                         scheduleRequested();
                                 });
    section(page, rows, "settingsZenAboutHeading", strings::get("settings.about"));
    auto *aboutButton = listAction(
            page, rows, "settingsZenAbout", strings::get("settings.zen_about"),
            [this] {
                if (actions.aboutRequested)
                    actions.aboutRequested();
            },
            true);
    // The version reads as a description, not as a chosen value.
    aboutButton->setDescription(AboutPage::versionText());
    rows->addStretch(1);
}

void ZenPage::bind(bool warmthSupported, Actions value)
{
    actions = std::move(value);
    lightButton->setCaption(strings::get(warmthSupported ? "settings.zen_light_caption"
                                                         : "settings.zen_light_brightness"));
}

void ZenPage::setMarkVisible(bool visible)
{
    if (markBox)
        markBox->setVisible(visible);
}

int ZenPage::fitLeave(bool shown, bool leaveInHeading,
                      const std::function<void(QWidget *)> &widgetCreated)
{
    // A landscape screen is short, so the hold button moves into the
    // heading as a cell, and the bar with its note goes.
    if (!leave)
        return 0;
    if (leaveInHeading != (leave->parentWidget() != leaveBar)) {
        if (leaveInHeading) {
            // The hold cell goes before the close cell.
            headingLayout->insertWidget(headingLayout->indexOf(closeButton), leave);
            leave->setFixedWidth(leave->cellWidth());
        } else {
            leaveLayout->insertWidget(0, leave);
            leave->setMinimumWidth(0);
            leave->setMaximumWidth(QWIDGETSIZE_MAX);
        }
        leave->setCell(leaveInHeading);
        // Reparenting makes Qt resolve the button palette against the new row.
        if (widgetCreated)
            widgetCreated(leave);
    }
    leave->setVisible(shown);
    leaveBar->setVisible(shown && !leaveInHeading);
    return shown && !leaveInHeading ? leaveBar->sizeHint().height() : 0;
}

void ZenPage::setDarkMode(bool checked, bool enabled)
{
    if (!darkOption)
        return;
    darkOption->setChecked(checked);
    darkOption->setEnabled(enabled);
}

bool ZenPage::setLightAvailable(bool available)
{
    if (!lightButton)
        return false;
    const bool changed = lightButton->isVisibleTo(page) != available;
    lightButton->setVisible(available);
    return changed;
}

bool ZenPage::setSync(bool show, bool enabled, const QString &last, const QString &automatic)
{
    if (!syncSection)
        return false;
    const bool changed = syncSection->isVisibleTo(page) != show;
    for (QWidget *row : { syncSection, static_cast<QWidget *>(syncButton),
                          static_cast<QWidget *>(automaticButton) })
        row->setVisible(show);
    syncButton->setDescription(last);
    syncButton->setEnabled(enabled);
    automaticButton->setCaption(automatic);
    automaticButton->setEnabled(enabled);
    return changed;
}

} // namespace kobalt::reader
