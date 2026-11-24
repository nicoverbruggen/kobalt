#pragma once
#include "../update/progress.h"
#include "support/strings.h"
#include "ui/style/fonts.h"
#include <QDialog>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

namespace kobalt::nickel {
// The reader window closes before the profile backup. This dialog belongs to
// the update and stays visible over Nickel until reboot or a terminal error.
class UpdateWindow final : public QDialog
{
public:
    UpdateWindow() : QDialog(nullptr, Qt::Dialog | Qt::FramelessWindowHint)
    {
        setObjectName("kobaltUpdateWindow");
        setWindowModality(Qt::ApplicationModal);
        setAttribute(Qt::WA_DeleteOnClose);
        setStyleSheet("QDialog#kobaltUpdateWindow { border: 3px solid black; }"
                      "QDialog, QLabel, QPushButton { background: white; color: black; }"
                      "QProgressBar { background: white; border: 2px solid black; }"
                      "QProgressBar::chunk { background: black; }");
        auto *layout = new QVBoxLayout(this);
        const int margin = ui::metrics::spacing::gutter;
        layout->setContentsMargins(margin, margin, margin, margin);
        layout->setSpacing(ui::metrics::spacing::section);
        title = new QLabel(strings::get("about.update_title"), this);
        title->setFont(ui::chromeFont(ui::metrics::text::pageHeading));
        layout->addWidget(title);
        label = new QLabel(strings::get("about.update_prepare"), this);
        label->setFont(ui::interfaceFont(ui::metrics::text::body));
        label->setWordWrap(true);
        layout->addWidget(label);
        bar = new QProgressBar(this);
        bar->setTextVisible(false);
        bar->setFixedHeight(ui::px(22));
        layout->addWidget(bar);
        bar->hide();
        closeButton = new QPushButton(strings::get("about.update_close"), this);
        closeButton->setFont(ui::chromeFont(ui::metrics::text::body));
        layout->addWidget(closeButton, 0, Qt::AlignRight);
        closeButton->hide();
        connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);
    }

    void progress(update::Phase phase, int percent)
    {
        const char *key = nullptr;
        switch (phase) {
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
        label->setText(strings::get(key));
        bar->setVisible(percent >= 0);
        if (percent >= 0)
            bar->setValue(percent);
    }

    void finish(const QString &text, bool failed)
    {
        bar->hide();
        if (!failed)
            title->setText(strings::get("about.update_restart"));
        label->setText(text);
        closeButton->setVisible(failed);
    }

    void reject() override
    {
        if (closeButton->isVisible())
            QDialog::reject();
    }

private:
    QLabel *title;
    QLabel *label;
    QProgressBar *bar;
    QPushButton *closeButton;
};
} // namespace kobalt::nickel
