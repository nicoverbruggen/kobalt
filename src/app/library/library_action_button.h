#pragma once
#include "ui/controls/panel.h"
#include <QVector>
#include <functional>

class QLabel;
class QPushButton;
class QVBoxLayout;

namespace kobalt::ui {
class Button;
class CaptionDropdown;
class CellButton;
class DescribedOption;
class ListHeader;
class ListRow;
class PagerBar;
class RadioList;
} // namespace kobalt::ui

namespace kobalt::library {
ui::Button *libraryActionButton(QWidget *parent, const QString &text, const char *name,
                                bool primary);
} // namespace kobalt::library
