#pragma once

namespace kobalt::ui {
class CaptionDropdown;
}

#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/buttons/caption_dropdown.h"
#include "ui/controls/paging.h"
#include "ui/controls/panel.h"
#include "ui/controls/rows/list_row.h"
#include "storage/saved_words.h"
#include <QHash>
#include <QPointer>
#include <functional>

namespace kobalt {
class WordLayoutButton final : public ui::CellButton
{
public:
    WordLayoutButton(QWidget *parent, const char *name);
    void setLargeWords(bool enabled);
};

// Asks before removing a saved word, over `host`. `confirmed` runs on Remove.
} // namespace kobalt
