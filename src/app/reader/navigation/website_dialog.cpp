#include "website_dialog.h"
#include "ui/controls/labels/private_text_label.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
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
                      { " ", strings::get("link_panel.browser_confirmation"), {}, "browserPrompt" },
                      { strings::get("common.cancel"), "linkNo" },
                      { strings::get("link_panel.open_browser"), "linkOpen" })
{
    setObjectName("browserConfirmation");
    auto *content = card();
    address = descriptionLabel();
    address->setObjectName("browserUrl");
    auto *heading = address->parentWidget();
    auto *headingRows = static_cast<QVBoxLayout *>(heading->layout());
    headingRows->removeWidget(address);
    headingRows->setContentsMargins(metrics::chrome::inset, metrics::notice::cardMargins.top(),
                                    metrics::chrome::inset, metrics::notice::headingGap);
    address->setMinimumHeight(0);
    address->setMaximumHeight(QWIDGETSIZE_MAX);
    // Keep the scroll area in the card's body. Qt's nested height-for-width
    // layout can undercount it when the footer switches to stacked buttons.
    auto *addressRow = new QWidget(content);
    auto *addressLayout = new QVBoxLayout(addressRow);
    addressLayout->setContentsMargins(metrics::chrome::inset, 0, metrics::chrome::inset,
                                      metrics::notice::cardMargins.bottom());
    addressLayout->setSpacing(0);
    scroll = new WebsiteAddressScrollArea(addressRow);
    scroll->setObjectName("browserUrlScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    address->setTextFormat(Qt::PlainText);
    address->setWordWrap(true);
    address->setAlignment(Qt::AlignCenter | Qt::AlignTop);
    address->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    // An address has no words to balance, so it wraps as Qt wraps it, with or
    // without a selection. Labels paint their own text under a host's
    // application sheet, without a selection, so the address is selectable
    // only on other hosts.
    if (auto *label = dynamic_cast<ui::InterfaceLabel *>(address))
        label->setBalancedWrapping(false);
    if (!ui::hostSheet())
        address->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    ui::setTreeLook(address, ui::looks::font(chrome::descriptionText));
    scroll->setWidget(address);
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
    address->ensurePolished();
    // Qt shows the scroll bar even for a short address that fits. Show it
    // only for an address taller than the box.
    const int needed =
            qMax<int>(ui::px(60),
                      ui::wrappedInterfaceTextHeight(address->text(), address->font(), textWidth));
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
