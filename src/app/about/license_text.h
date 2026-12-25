#pragma once
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/paged_text.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/paging.h"
#include <QFrame>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <functional>

namespace kobalt {
// A notice as the license page shows it: without the indentation and the line
// breaks that only fit it to a printed page.
QString licenseParagraphs(const QString &notice);

class LicenseText : public ui::PagedText
{
public:
    explicit LicenseText(QWidget *parent);
    void setText(const QString &text);
};

// The project list and each license page use the header geometry: a caption
// strip, a back cell and the title in the brand serif.
} // namespace kobalt
