#pragma once
#include <QVBoxLayout>
#include <QHBoxLayout>
#include "ui/style/look.h"
#include "ui/style/private_text.h"
#include <QButtonGroup>
#include <QFrame>

namespace kobalt::ui {
class SegmentedRow
{
public:
    SegmentedRow(QWidget *parent, QVBoxLayout *rows, const char *name, const QString &label,
                 const QString &detail = {});
    QPushButton *add(const QString &name, const QString &text = {});
    void prepend(QWidget *control);
    // A control after the segments, such as a toggle that belongs to them.
    void append(QWidget *control);

private:
    QHBoxLayout *row;
    QFrame *frame;
    QHBoxLayout *layout;
    QButtonGroup *group;
};
} // namespace kobalt::ui
