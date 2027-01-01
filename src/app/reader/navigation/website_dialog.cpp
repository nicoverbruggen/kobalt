#include "website_dialog.h"
#include "ui/controls/labels/private_text_label.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/paging.h"
#include "ui/controls/panel.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/theme.h"
#include "support/strings.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include <QPainter>
#include <QScrollArea>
#include <QTextEdit>
#include <QtMath>

namespace kobalt {
namespace metrics = ui::metrics;
namespace chrome = ui::metrics::chrome;

namespace {
class WebsiteAddressScrollArea final : public QScrollArea
{
public:
    explicit WebsiteAddressScrollArea(QWidget *parent) : QScrollArea(parent) { }

    QSize minimumSizeHint() const override
    {
        // The dialog supplies the viewport size. Keep native scrollbar hints
        // out of the card's minimum-size calculation.
        return QSize(0, 0);
    }
};
} // namespace

WebsiteDialog::WebsiteDialog(QWidget *parent)
    : ui::ChoiceModal(parent,
                      { {}, strings::get("link_panel.browser_confirmation"), {}, "browserPrompt" },
                      { strings::get("common.cancel"), "linkNo" },
                      { strings::get("link_panel.open_browser"), "linkOpen" })
{
    setObjectName("browserConfirmation");
    auto *content = card();
    auto *headingRows = titleLabel()->parentWidget()->layout();
    headingRows->setContentsMargins(metrics::chrome::inset, metrics::notice::cardMargins.top(),
                                    metrics::chrome::inset, metrics::notice::headingGap);
    // Keep the scroll area in the card's body. Qt's nested height-for-width
    // layout can undercount it when the footer switches to stacked buttons.
    auto *addressRow = new QWidget(content);
    auto *addressLayout = new QVBoxLayout(addressRow);
    addressLayout->setContentsMargins(metrics::chrome::inset, 0, metrics::chrome::inset,
                                      metrics::notice::cardMargins.bottom());
    addressLayout->setSpacing(0);
    if (ui::hostSheet()) {
        // Under a host sheet, retain Kobalt's nonselectable label and painting.
        auto *area = new WebsiteAddressScrollArea(addressRow);
        address = new ui::InterfaceLabel(area);
        address->setObjectName("browserUrl");
        address->setTextFormat(Qt::PlainText);
        address->setWordWrap(true);
        address->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
        address->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        ui::setTreeLook(address, ui::looks::font(chrome::descriptionText));
        area->setObjectName("browserUrlScroll");
        area->setWidgetResizable(true);
        area->setWidget(address);
        scroll = area;
    } else {
        // A selectable QLabel clips unbroken paths. Let the same document wrap,
        // hit-test and paint the address and its selection.
        selectableAddress = new QTextEdit(addressRow);
        selectableAddress->setObjectName("browserUrl");
        selectableAddress->setReadOnly(true);
        selectableAddress->setTabChangesFocus(true);
        selectableAddress->setTextInteractionFlags(Qt::TextSelectableByMouse
                                                   | Qt::TextSelectableByKeyboard);
        selectableAddress->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        selectableAddress->document()->setDocumentMargin(0);
        ui::setLook(selectableAddress, ui::looks::font(chrome::descriptionText));
        ui::setLook(selectableAddress->viewport(), ui::Look().filled(ui::Tone::Paper));
        scroll = selectableAddress;
    }
    scroll->setFrameShape(QFrame::NoFrame);
    addressLayout->addWidget(scroll);
    content->rows()->insertWidget(1, addressRow);
    error = new ui::InterfaceLabel(strings::get("link_panel.browser_unavailable"), content);
    error->setObjectName("browserError");
    error->setWordWrap(true);
    error->setAlignment(Qt::AlignCenter);
    content->rows()->insertWidget(2, error);
    error->setTextFormat(Qt::PlainText);
    error->hide();
    connect(secondaryButton(), &QPushButton::clicked, this, [this] {
        if (dismissed)
            dismissed();
    });
    confirm = primaryButton();
    connect(confirm, &QPushButton::clicked, this, [this] {
        const QUrl url(destination, QUrl::StrictMode);
        if (!url.isValid() || url.host().isEmpty()
            || (url.scheme() != "http" && url.scheme() != "https"))
            return;
        if (browserAvailable && browserAvailable() && openBrowser && openBrowser(url)) {
            if (dismissed)
                dismissed();
        } else {
            error->show();
            arrange();
        }
    });
}

void WebsiteDialog::open(const QString &target)
{
    destination = target;
    if (selectableAddress) {
        selectableAddress->setPlainText(target);
        selectableAddress->setAlignment(Qt::AlignHCenter);
    } else
        address->setText(target);
    const QUrl url(target, QUrl::StrictMode);
    const bool available = url.isValid() && !url.host().isEmpty()
            && (url.scheme() == "http" || url.scheme() == "https") && browserAvailable
            && browserAvailable();
    confirm->setEnabled(available);
    error->setVisible(!available);
    arrange();
    show();
    raise();
    confirm->setFocus();
}

void WebsiteDialog::arrange()
{
    const int width = qMin<int>(metrics::notice::cardWidth,
                                parentWidget()->width() - 2 * metrics::notice::sideClearance);
    const auto margins = card()->rows()->contentsMargins();
    const auto headingMargins = scroll->parentWidget()->layout()->contentsMargins();
    const int textWidth = qMax(1,
                               width - margins.left() - margins.right() - headingMargins.left()
                                       - headingMargins.right());
    int textHeight;
    if (selectableAddress) {
        selectableAddress->ensurePolished();
        auto *document = selectableAddress->document();
        document->setTextWidth(textWidth);
        textHeight = qCeil(document->size().height());
        // The live viewport may already be narrower because of its scrollbar.
        document->setTextWidth(selectableAddress->viewport()->width());
    } else {
        address->ensurePolished();
        textHeight = address->heightForWidth(textWidth);
    }
    // Qt shows the scroll bar even for a short address that fits. Show it
    // only for an address taller than the box.
    const int needed = qMax<int>(ui::px(60), textHeight);
    const int most = qMax<int>(chrome::actionHeight, height() / 3);
    scroll->setVerticalScrollBarPolicy(needed > most ? Qt::ScrollBarAsNeeded
                                                     : Qt::ScrollBarAlwaysOff);
    scroll->setFixedHeight(qMin(most, needed));
    scroll->parentWidget()->setFixedHeight(scroll->height() + headingMargins.top()
                                           + headingMargins.bottom());
    card()->fitToWidth(width);
    centerCard();
}

void WebsiteDialog::resizeEvent(QResizeEvent *event)
{
    ui::ModalOverlay::resizeEvent(event);
    if (scroll)
        arrange();
}
} // namespace kobalt
