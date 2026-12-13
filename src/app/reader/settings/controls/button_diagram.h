#pragma once
#include "platform/api/page_buttons.h"
#include <QWidget>
#include <QTransform>
#include <functional>

namespace kobalt::reader {
class ButtonDiagram final : public QWidget
{
    class DiagramButton;

public:
    ButtonDiagram(QWidget *parent, const pageButtons::Buttons &buttons, int width, int turns,
                  std::function<void(int)> choose);

    void swapKeyPositions();

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QTransform transform;
    QVector<DiagramButton *> keys;
    bool volume;
    bool bottom;
};
} // namespace kobalt::reader
