#include "transfer_dialog.h"
#include "app/transfer_qr.h"
#include "library/transfer_server.h"
#include "support/strings.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/panel.h"
#include "ui/controls/text.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/modal_action.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include <QGridLayout>
#include <QHideEvent>
#include <QPainter>
#include <QPixmap>

namespace kobalt::library {
namespace {
class PairingDivider final : public QLabel
{
public:
    using QLabel::QLabel;

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        const int stroke = ui::metrics::control::border;
        const auto color = ui::dividerColor(this);
        const int x = width() / 2, y = height() / 2;
        if (width() > height()) {
            const int gap = fontMetrics().boundingRect(text()).width() / 2 + ui::px(30);
            p.fillRect(0, y, x - gap, stroke, color);
            p.fillRect(x + gap, y, x - gap, stroke, color);
        } else {
            const int gap = fontMetrics().height() / 2 + ui::px(20);
            p.fillRect(x, 0, stroke, y - gap, color);
            p.fillRect(x, y + gap, stroke, y - gap, color);
        }
        p.setPen(ui::labelInk(this));
        ui::drawOpticalPrivateText(p, rect(), text(), Qt::AlignCenter);
    }
};

class PinLabel final : public QLabel
{
public:
    using QLabel::QLabel;

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        const auto ink = ui::labelInk(this);
        p.setRenderHint(QPainter::Antialiasing);
        const int gap = ui::px(9);
        const int stroke = qMax(1, ui::px(3));
        const int cell = (width() - 3 * gap) / 4;
        QRect box(0, 0, cell, height());
        for (const auto digit : text()) {
            p.setPen(QPen(ui::dividerColor(this).darker(115), stroke));
            const qreal inset = stroke / 2.0;
            p.drawRoundedRect(QRectF(box).adjusted(inset, inset, -inset, -inset), ui::px(9),
                              ui::px(9));
            p.setPen(ink);
            ui::drawOpticalPrivateText(p, box, QString(digit), Qt::AlignCenter);
            box.translate(cell + gap, 0);
        }
    }
};

QString summary(const TransferStatus &state)
{
    const auto size = state.bytes < 100000 ? QStringLiteral("<0.1")
                                           : QString::number(state.bytes / 1000000.0, 'f', 1);
    return state.received == 1 ? strings::get("transfer.one").arg(size)
                               : strings::get("transfer.many").arg(state.received).arg(size);
}
} // namespace

TransferDialog::TransferDialog(QWidget *parent, bool privateShelf)
    : ModalOverlay(parent),
      destinationText(privateShelf ? strings::get("transfer.private")
                                   : strings::get("transfer.public"))
{
    setObjectName("transferBooks");
    setDimmed(true);
    setStandardModal(true);
    using namespace ui::metrics;
    instructions = card()->heading(strings::get("transfer.starting"), {}, "modalDescription").title;
    ui::setTreeLook(instructions, ui::looks::font(ui::px(28)).strong(false));

    connection = new QWidget(card());
    auto *column = new QVBoxLayout(connection);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    const auto label = [](QWidget *parent, const char *name, const QString &value, int pixels,
                          bool bold = false) {
        auto *line = new ui::InterfaceLabel(value, parent);
        line->setObjectName(name);
        line->setTextFormat(Qt::PlainText);
        line->setAlignment(Qt::AlignCenter);
        line->setWordWrap(true);
        ui::setTreeLook(line, ui::looks::font(pixels, bold));
        return line;
    };

    auto *methods = new ui::Panel(connection);
    methods->setDividers(Qt::TopEdge);
    column->addWidget(methods);
    auto *grid = new QGridLayout(methods);
    grid->setHorizontalSpacing(0);
    grid->setVerticalSpacing(0);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(2, 1);
    scan = label(methods, "transferScan", strings::get("transfer.scan"), ui::px(26));
    manual = label(methods, "transferManual", strings::get("transfer.manual"), ui::px(26));
    for (auto *heading : { scan, manual })
        ui::setTreeLook(heading,
                        ui::looks::font(ui::px(26)).typeface(ui::Face::Chrome).strong(false));
    grid->addWidget(scan, 0, 0);
    grid->addWidget(manual, 0, 2);
    auto *rule = new PairingDivider(strings::get("transfer.or"), methods);
    rule->setObjectName("transferOr");
    ui::setTreeLook(rule, ui::looks::font(ui::px(22), true));
    divider = rule;
    grid->addWidget(divider, 0, 1, 4, 1);
    // Keep the caption outside the row shared by the QR code and manual pairing.
    qr = new QLabel(methods);
    qr->setObjectName("transferQr");
    qr->setAlignment(Qt::AlignCenter);
    grid->addWidget(qr, 2, 0);
    noPin = label(methods, "transferNoPin", strings::get("transfer.no_pin"), ui::px(26));
    ui::setTreeLook(noPin, ui::looks::font(ui::px(26)).inked(ui::Tone::Note));
    grid->addWidget(noPin, 3, 0);

    details = new QWidget(methods);
    auto *browser = new QVBoxLayout(details);
    browser->setContentsMargins(0, 0, 0, 0);
    browser->addStretch();
    shortcut = label(details, "transferShortcut", {}, chrome::descriptionText, true);
    shortcut->setWordWrap(false);
    browser->addWidget(shortcut);
    auto *numeric = new QHBoxLayout;
    numeric->setSpacing(ui::px(12));
    numeric->addStretch();
    alternative =
            label(details, "transferAlternative", strings::get("transfer.alternative"), ui::px(24));
    ui::setTreeLook(alternative, ui::looks::font(ui::px(24)).slanted().inked(ui::Tone::Note));
    numeric->addWidget(alternative);
    address = label(details, "transferAddress", {}, chrome::descriptionText, true);
    address->setWordWrap(false);
    numeric->addWidget(address);
    numeric->addStretch();
    browser->addLayout(numeric);
    pin = new QHBoxLayout;
    pin->setSpacing(ui::px(28));
    pin->addStretch();
    pin->addWidget(
            label(methods, "transferPinPrompt", strings::get("transfer.pin"), ui::px(25), true));
    code = new PinLabel(methods);
    code->setObjectName("transferCode");
    ui::setTreeLook(code, ui::looks::font(ui::px(37)).strong(false));
    pin->addWidget(code);
    pin->addStretch();
    grid->addLayout(pin, 3, 2);
    browser->addStretch();
    grid->addWidget(details, 2, 2);

    auto *progress = new ui::Panel(connection);
    progress->setDividers(Qt::TopEdge);
    auto *summaryRows = new QVBoxLayout(progress);
    status = label(progress, "transferStatus", {}, notice::descriptionText, true);
    destination = label(progress, "transferDestination", {}, chrome::descriptionText);
    summaryRows->addWidget(status);
    summaryRows->addWidget(destination);
    column->addWidget(progress);
    card()->rows()->addWidget(connection);
    connection->hide();
    finish = ui::makeModalButton(card(), { strings::get("common.done"), "transferDone" }, true);
    card()->adaptiveActions({ finish });
    connect(finish, &QPushButton::clicked, this, &TransferDialog::requestFinish);
}

void TransferDialog::finishSession()
{
    if (!done || !finish->isEnabled())
        return;
    finish->setEnabled(false);
    const auto action = done;
    action();
}

void TransferDialog::cancelTermination()
{
    if (!confirmation)
        return;
    auto *modal = confirmation;
    confirmation = nullptr;
    modal->hide();
    modal->deleteLater();
    finish->setFocus();
}

void TransferDialog::requestFinish()
{
    if (confirmation || !done)
        return;
    if (receiving.isEmpty())
        return finishSession();
    auto *modal =
            new ui::ChoiceModal(this,
                                { strings::get("transfer.terminate_description"),
                                  strings::get("transfer.terminate_title"),
                                  {} },
                                { strings::get("common.cancel"), "transferTerminateCancel" },
                                { strings::get("transfer.stop"), "transferTerminateConfirm" });
    confirmation = modal;
    modal->setObjectName("transferTermination");
    const auto cancel = [this, modal] {
        if (confirmation == modal)
            cancelTermination();
    };
    modal->dismissed = cancel;
    connect(modal->secondaryButton(), &QPushButton::clicked, this, cancel);
    connect(modal->primaryButton(), &QPushButton::clicked, this, [this, modal] {
        if (confirmation != modal)
            return;
        const bool current = !uploadActive || uploadActive->exchange(false);
        cancelTermination();
        if (current)
            finishSession();
    });
    modal->show();
    modal->raise();
    modal->secondaryButton()->setFocus();
}

void TransferDialog::updateStatus(const TransferStatus &state, bool wifiLost)
{
    if (state.stopped || state.failed || state.expired || wifiLost) {
        auto text = wifiLost    ? strings::get("transfer.lost")
                : state.expired ? strings::get("transfer.expired")
                : state.failed  ? strings::get("transfer.failed")
                                : QString();
        if (state.received)
            text = (text + '\n' + summary(state)).trimmed();
        message(text);
        return;
    }
    if (state.url.isEmpty())
        return;
    if (connection->isHidden()) {
        address->setText(state.url);
        code->setText(state.code);
        modules = transferQr(state.qrUrl);
        scan->setVisible(!modules.isNull());
        noPin->setVisible(!modules.isNull());
        divider->setVisible(!modules.isNull());
        auto *grid = static_cast<QGridLayout *>(manual->parentWidget()->layout());
        grid->setColumnStretch(0, modules.isNull() ? 0 : 1);
        qr->setVisible(!modules.isNull());
        connection->show();
    }
    if (receiving != state.receiving || uploadActive != state.uploadActive)
        cancelTermination();
    receiving = state.receiving;
    uploadActive = state.uploadActive;
    shortcut->setText(state.localUrl);
    shortcut->setVisible(!state.localUrl.isEmpty());
    alternative->setVisible(!state.localUrl.isEmpty());
    const bool uploading = !receiving.isEmpty();
    finish->setText(uploading ? strings::get("transfer.stop") : strings::get("transfer.end"));
    status->setText(uploading                ? strings::get("transfer.receiving")
                            : state.received ? summary(state)
                                             : strings::get("transfer.waiting"));
    destination->setText(uploading || state.received ? destinationText
                                                     : strings::get("transfer.directions"));
    fitConnection();
}

void TransferDialog::fitConnection()
{
    using ui::px;
    const int cardWidth = qMin(width() - 2 * int(ui::metrics::notice::sideClearance), px(988));
    const bool narrow = !modules.isNull() && cardWidth < px(850) && height() > width();
    const bool small = height() < px(narrow ? 1080 : 850);
    const bool compact = height() < px(narrow ? 1280 : 980);
    instructions->setText(strings::get("transfer.instructions"));
    ui::setTreeLook(instructions, ui::looks::font(px(small ? 22 : 28)).strong(false));

    // The directions may wrap where the destination fits on one line. Reserve
    // both lines before the first upload so the card never needs to recenter.
    const int summaryInset = ui::metrics::chrome::inset;
    const int padding = compact ? px(8) : int(ui::metrics::spacing::section);
    auto *rows = status->parentWidget()->layout();
    rows->setContentsMargins(summaryInset, padding, summaryInset, padding);
    rows->setSpacing(compact ? px(4) : int(ui::metrics::notice::headingGap));
    ui::setTreeLook(
            status,
            ui::looks::font(small ? px(22) : int(ui::metrics::notice::descriptionText), true));
    ui::setTreeLook(destination,
                    ui::looks::font(small ? px(20) : int(ui::metrics::chrome::descriptionText)));
    const int textWidth = cardWidth - 2 * (summaryInset + int(ui::metrics::notice::cardBorder));
    destination->setMinimumHeight(
            qMax(ui::wrappedInterfaceTextHeight(strings::get("transfer.directions"),
                                                destination->font(), textWidth),
                 ui::wrappedInterfaceTextHeight(destinationText, destination->font(), textWidth)));
    auto *grid = static_cast<QGridLayout *>(manual->parentWidget()->layout());
    if (narrow != stacked) {
        stacked = narrow;
        for (QWidget *widget : { static_cast<QWidget *>(manual), details, divider })
            grid->removeWidget(widget);
        grid->removeItem(pin);
        grid->addLayout(pin, stacked ? 7 : 3, stacked ? 0 : 2);
        grid->setColumnStretch(2, stacked ? 0 : 1);
        grid->addWidget(manual, stacked ? 5 : 0, stacked ? 0 : 2);
        grid->addWidget(details, stacked ? 6 : 2, stacked ? 0 : 2);
        grid->addWidget(divider, stacked ? 4 : 0, stacked ? 0 : 1, stacked ? 1 : 4, 1);
    }
    const int pad = px(compact ? 8 : 36);
    const int inset = px(stacked ? 48 : 22);
    const int headingPad = px(compact ? 8 : stacked ? 29 : 32);
    instructions->parentWidget()->layout()->setContentsMargins(px(18), headingPad, px(18),
                                                               headingPad);
    grid->setContentsMargins(inset, pad, inset, pad);
    grid->setRowMinimumHeight(1, px(compact ? 4 : 18));
    grid->setRowMinimumHeight(8, stacked ? px(compact ? 4 : 12) : 0);
    noPin->setContentsMargins(0, px(stacked && !compact ? 10 : 0), 0, 0);
    pin->setContentsMargins(0, px(stacked ? (compact ? 8 : 24) : 0), 0, 0);
    if (stacked) {
        divider->setMinimumWidth(0);
        divider->setMaximumWidth(QWIDGETSIZE_MAX);
        divider->setFixedHeight(px(compact ? 48 : 94));
    } else {
        divider->setMinimumHeight(0);
        divider->setMaximumHeight(QWIDGETSIZE_MAX);
        divider->setFixedWidth(px(56));
    }
    details->layout()->setSpacing(px(compact ? 8 : stacked ? 6 : 20));
    details->layout()->setContentsMargins(0, px(stacked && !compact ? 20 : 0), 0, 0);
    code->setFixedSize(px(223), px(compact ? 56 : 70));
    const bool alias = !shortcut->text().isEmpty();
    const int available = cardWidth - 2 * inset - 2 * int(ui::metrics::notice::cardBorder);
    const int column = stacked || modules.isNull() ? available : (available - divider->width()) / 2;
    // Fit the complete HTTP address, including any nonstandard port.
    const auto fit = [&](QLabel *line, int pixels, int space, bool bold) {
        auto font = ui::interfaceFont(pixels);
        font.setBold(bold);
        const auto measured = ui::interfaceTextWidth(line->text(), font);
        if (measured > space)
            pixels = qMax(1, pixels * space / measured);
        auto look = ui::looks::font(pixels, bold);
        if (!bold)
            look.inked(ui::Tone::Note);
        ui::setTreeLook(line, look);
    };
    const int primary = px(small ? 32 : stacked ? 46 : 42);
    fit(shortcut, primary, column, true);
    fit(address, alias ? px(27) : primary,
        column - (alias ? alternative->sizeHint().width() + px(16) : 0), !alias);
    if (!modules.isNull()) {
        const int limit = qMin(column,
                               px(compact           ? (height() < px(850) ? 164 : 246)
                                          : stacked ? 340
                                                    : 380));
        const int side = modules.width() * qMax(1, limit / modules.width());
        if (qr->sizeHint().width() != side)
            qr->setPixmap(QPixmap::fromImage(modules.scaled(side, side)));
    }
    card()->fitToWidth(cardWidth);
    centerCard();
}

void TransferDialog::resizeEvent(QResizeEvent *event)
{
    if (!connection || connection->isHidden())
        ModalOverlay::resizeEvent(event);
    else
        fitConnection();
}

void TransferDialog::message(const QString &text, bool closing)
{
    cancelTermination();
    receiving.clear();
    uploadActive.reset();
    connection->hide();
    modules = QImage();
    qr->clear();
    code->clear();
    address->clear();
    shortcut->clear();
    shortcut->hide();
    instructions->setText(text);
    finish->setText(strings::get("common.done"));
    finish->setEnabled(!closing);
    fitCard();
}

void TransferDialog::connecting()
{
    message(strings::get("kosync.connecting"));
    finish->setText(strings::get("common.cancel"));
}

void TransferDialog::connectionFailed()
{
    message(strings::get("transfer.no_address"));
}

void TransferDialog::importing()
{
    message(strings::get("transfer.importing"), true);
}

void TransferDialog::importFailed()
{
    message(strings::get("transfer.import_failed"));
}

void TransferDialog::hideEvent(QHideEvent *event)
{
    cancelTermination();
    ModalOverlay::hideEvent(event);
    const auto stop = hidden;
    if (stop)
        stop();
}
} // namespace kobalt::library
