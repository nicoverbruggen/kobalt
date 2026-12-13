#include "chapter_header.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/controls/icons.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/controls/text.h"
#include "ui/controls/labels/interface_label.h"
#include "support/strings.h"
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionButton>

namespace kobalt::reader {
ChapterHeader::ChapterHeader(QWidget *parent) : QPushButton(parent)
{
    setObjectName("readingMenu");
    kobalt::ui::setTreeLook(this, kobalt::ui::Look().minimumHeight(0).padded(0));
    setUpdatesEnabled(false);
    // The page handles taps on the strip, including the bookmark corner.
    // On firmware 4 a touch on this button never became a click.
    setAttribute(Qt::WA_TransparentForMouseEvents);
}
} // namespace kobalt::reader
