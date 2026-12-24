#pragma once
#include "../update/progress.h"
#include "native_font_scale.h"
#include "support/strings.h"
#include "ui/style/fonts.h"
#include "ui/dialogs/modal_action.h"
#include "ui/controls/labels/interface_label.h"
#include <QPainterPath>
#include <QDialog>
#include <QLabel>
#include <QProgressBar>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace kobalt::nickel {
// Qt's busy indicator animates. A static hatch needs only one e-ink refresh.
class UpdateProgressBar final : public QProgressBar
{
public:
    using QProgressBar::QProgressBar;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        if (value() >= minimum()) {
            QProgressBar::paintEvent(event);
            return;
        }
        QPainter painter(this);
        painter.fillRect(rect(), Qt::black);
        const QRect inside = rect().adjusted(2, 2, -2, -2);
        painter.setClipRect(inside);
        painter.fillRect(inside, Qt::white);
        painter.setPen(QPen(Qt::black, ui::px(3)));
        for (int x = inside.left() - inside.height(); x <= inside.right(); x += ui::px(14))
            painter.drawLine(x, inside.bottom(), x + inside.height(), inside.top());
    }
};

// The reader window closes before the profile backup. This dialog belongs to
// the update and stays visible over Nickel until reboot or a terminal error.
class UpdateWindow final : public QDialog
{
public:
    enum class Mode { Update, Validation };

    explicit UpdateWindow(Mode mode = Mode::Update)
        : QDialog(nullptr, Qt::Dialog | Qt::FramelessWindowHint)
    {
        setObjectName("kobaltUpdateWindow");
        // Firmware 4 sends this window touches only. Kobalt's touch input
        // turns them into clicks only in its own windows.
        setProperty("kobalt_touch_window", true);
        // Kobalt scales this text for Large Print itself.
        ignoreNativeFontScale(this);
        setWindowModality(Qt::ApplicationModal);
        setAttribute(Qt::WA_DeleteOnClose);
        setStyleSheet("QDialog#kobaltUpdateWindow { border: 3px solid black; }"
                      "QDialog, QLabel, QPushButton { background: white; color: black; }"
                      "QProgressBar { background: white; border: 2px solid black; }"
                      "QProgressBar::chunk { background: black; }");
        auto *frame = new QVBoxLayout(this);
        frame->setContentsMargins(3, 3, 3, 3);
        frame->setSpacing(0);
        auto *layout = new QVBoxLayout;
        frame->addLayout(layout);
        const int margin = ui::metrics::spacing::gutter;
        layout->setContentsMargins(margin, margin, margin, margin);
        layout->setSpacing(ui::metrics::spacing::section);
        const bool validating = mode == Mode::Validation;
        auto *title = new ui::InterfaceLabel(
                strings::get(validating ? "native_ui.validating" : "about.update_title"), this);
        title->setWordWrap(validating);
        title->setFont(ui::brandFont(ui::px(60)));
        auto *heading = new QHBoxLayout;
        heading->setSpacing(ui::metrics::spacing::row);
        auto *icon = new QLabel(this);
        icon->setPixmap(packageIcon(ui::px(60)));
        heading->addWidget(icon, 0, Qt::AlignVCenter);
        heading->addWidget(title, 1);
        layout->addLayout(heading);
        label = new ui::InterfaceLabel(strings::get("about.update_prepare"), this);
        label->setFont(ui::interfaceFont(ui::metrics::chrome::descriptionText));
        label->setWordWrap(true);
        layout->addWidget(label);
        if (validating)
            label->hide();
        bar = new UpdateProgressBar(this);
        bar->setTextVisible(false);
        bar->setFixedHeight(ui::px(22));
        layout->addWidget(bar);
        bar->reset();
        auto *actions = new QHBoxLayout;
        actions->setContentsMargins(0, 0, 0, 0);
        actions->setSpacing(0);
        frame->addLayout(actions);
        closeButton = ui::makeModalButton(
                this, { strings::get("about.update_close"), "closeUpdate" }, true);
        retryButton = ui::makeModalButton(
                this, { strings::get("about.retry_download"), "retryDownload" }, true);
        retryButton->setModalLeftRule(true);
        actions->addWidget(closeButton, 1);
        actions->addWidget(retryButton, 1);
        closeButton->hide();
        retryButton->hide();
        connect(closeButton, &QPushButton::clicked, this, &QDialog::reject);
        connect(retryButton, &QPushButton::clicked, this, [this] {
            closeButton->hide();
            retryButton->hide();
            bar->reset();
            bar->show();
            setMessage(strings::get("about.update_prepare"));
            if (retry)
                retry();
        });
    }

    std::function<void()> retry;

    void progress(update::Phase phase, int percent)
    {
        const char *key = nullptr;
        switch (phase) {
        case update::Phase::Storage:
            key = "about.update_storage";
            break;
        case update::Phase::Download:
            key = "about.update_download";
            break;
        case update::Phase::Verify:
            key = "about.update_verify";
            break;
        case update::Phase::Unpack:
            key = "about.update_unpack";
            break;
        case update::Phase::Backup:
            key = "about.update_backup";
            break;
        case update::Phase::Install:
            key = "about.update_install";
            break;
        }
        if (percent < 0)
            bar->reset();
        setMessage(strings::get(key));
        if (percent >= 0)
            bar->setValue(percent);
    }

    void finish(const QString &text, bool failed, bool canRetry = false)
    {
        bar->reset();
        bar->setVisible(!failed);
        setMessage(text);
        closeButton->setText(strings::get(canRetry ? "about.cancel_update" : "about.update_close"));
        ui::setModalActionPrimary(closeButton, !canRetry);
        retryButton->setVisible(canRetry);
        closeButton->setVisible(failed);
        adjustSize();
    }

    void reject() override
    {
        if (closeButton->isVisible())
            QDialog::reject();
    }

private:
    static QPixmap packageIcon(int size)
    {
        QPixmap icon(size, size);
        icon.fill(Qt::transparent);
        QPainter painter(&icon);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(size / 60.0, size / 60.0);
        painter.setPen(QPen(Qt::black, 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));

        QPainterPath box;
        box.moveTo(8, 18);
        box.lineTo(30, 7);
        box.lineTo(52, 18);
        box.lineTo(52, 42);
        box.lineTo(30, 53);
        box.lineTo(8, 42);
        box.closeSubpath();
        painter.drawPath(box);
        painter.drawLine(8, 18, 30, 29);
        painter.drawLine(30, 29, 52, 18);
        painter.drawLine(30, 29, 30, 53);
        painter.drawLine(19, 12, 41, 23);
        return icon;
    }

    void setMessage(const QString &message)
    {
        if (label->text() == message)
            return;
        label->setText(message);
        const int padding = 2 * (3 + int(ui::metrics::spacing::gutter));
        label->setFixedHeight(label->heightForWidth(qMax(1, width() - padding)));
        adjustSize();
    }

    ui::ActionButton *retryButton;
    QLabel *label;
    QProgressBar *bar;
    ui::ActionButton *closeButton;
};
} // namespace kobalt::nickel
