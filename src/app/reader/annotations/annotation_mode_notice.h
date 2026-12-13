#pragma once
#include "ui/style/theme.h"
#include <QLabel>
#include "ui/controls/panel.h"

namespace kobalt::ui {
class AnnotationModeNotice final : public Panel
{
public:
    explicit AnnotationModeNotice(QWidget *parent);
    void setModeEnabled(bool enabled);
    void centerIn(const QSize &viewport);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QLabel *state, *caption;
    bool modeEnabled = false;
};
} // namespace kobalt::ui
