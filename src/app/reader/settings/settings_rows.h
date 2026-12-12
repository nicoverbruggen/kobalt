#pragma once
#include <QString>

class QBoxLayout;
class QButtonGroup;
class QHBoxLayout;
class QPushButton;
class QWidget;

namespace kobalt::ui {
class DescribedOption;
class ListHeader;
} // namespace kobalt::ui

namespace kobalt::reader::settingsRows {
ui::DescribedOption *settingsOption(QWidget *parent, const QString &name, const QString &label,
                                    const QString &description, bool first = false,
                                    bool leading = false);
ui::ListHeader *section(QWidget *parent, QBoxLayout *rows, const char *name,
                        const QString &caption);
QPushButton *segmentButton(QWidget *parent, QHBoxLayout *layout, QButtonGroup *group,
                           const QString &name, const QString &text);
} // namespace kobalt::reader::settingsRows
