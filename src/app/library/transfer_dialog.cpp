#include "transfer_dialog.h"
#include "app/transfer_qr.h"
#include "library/transfer_server.h"
#include "support/strings.h"
#include "ui/controls/brand_icon.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/panel.h"
#include "ui/controls/options/described_option.h"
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
// The same book, arrow and reader as on the browser page, in the device palette.
class TransferArt final : public QWidget
{
public:
    using QWidget::QWidget;

    void paintEvent(QPaintEvent *) override
    {
        const auto &colors = ui::themeColors(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(width() / 232.0, height() / 116.0);
        const QPen ink(colors.ink, 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(ink);
        p.setBrush(colors.ink);
        p.drawRoundedRect(QRectF(8, 16, 73, 84), 10, 10);
        p.fillRect(QRect(22, 15, 60, 86), colors.ink);
        p.setPen(QPen(colors.paper, 2));
        p.drawLine(20, 22, 20, 75);
        p.drawLine(34, 37, 68, 37);
        p.drawLine(39, 44, 63, 44);
        p.setPen(ink);
        p.setBrush(colors.paper);
        p.drawRoundedRect(QRectF(10, 82, 70, 16), 8, 8);
        p.fillRect(QRect(28, 84, 49, 12), colors.paper);
        p.drawLine(18, 90, 72, 90);
        const QPoint ribbon[] = { { 49, 90 }, { 49, 109 }, { 55, 104 }, { 61, 109 }, { 61, 90 } };
        p.setBrush(colors.ink);
        p.drawPolygon(ribbon, 5);
        p.drawLine(96, 56, 135, 56);
        p.drawLine(123, 44, 135, 56);
        p.drawLine(123, 68, 135, 56);
        p.drawRoundedRect(QRectF(150, 12, 72, 94), 7, 7);
        p.setBrush(colors.paper);
        p.drawRoundedRect(QRectF(153, 10, 72, 94), 7, 7);
        p.drawRect(QRectF(160, 17, 58, 74));
        p.drawLine(185, 98, 193, 98);
        ui::paintBrandIcon(p, QRectF(176, 40, 26, 28), colors.ink);
    }
};

class PairingDivider final : public QLabel
{
public:
    using QLabel::QLabel;

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        const int stroke = ui::metrics::control::border;
        const auto color = ui::dividerColor(this);
        p.fillRect((width() - stroke) / 2, 0, stroke, height(), color);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(ui::themeColors(this).paper);
        p.setPen(QPen(color, stroke));
        const int radius = (width() - stroke) / 2;
        p.drawEllipse(QPointF(width() / 2.0, height() / 2.0), radius, radius);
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
        p.setPen(ink);
        const int gap = ui::px(10);
        const int cell = qMin((width() - 3 * gap) / 4, height() * 4 / 5);
        QRect box((width() - 4 * cell - 3 * gap) / 2, 0, cell, height());
        for (const auto digit : text()) {
            ui::paintEdges(p, box,
                           ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
                           ink);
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

TransferDialog::TransferDialog(QWidget *parent, bool privateShelf) : ModalOverlay(parent)
{
    setObjectName("transferBooks");
    setDimmed(true);
    setStandardModal(true);
    using namespace ui::metrics;
    const auto heading =
            card()->heading(strings::get("transfer.title"), strings::get("transfer.starting"),
                            "modalTitle", "modalDescription");
    instructions = heading.description;
    ui::setTreeLook(heading.title, ui::looks::brand(text::pageHeading));
    ui::setTreeLook(instructions, ui::looks::font(chrome::descriptionText));
    illustration = new TransferArt(card());
    illustration->setFixedSize(ui::px(204), ui::px(102));
    auto *header = static_cast<QVBoxLayout *>(heading.title->parentWidget()->layout());
    header->insertWidget(0, illustration, 0, Qt::AlignHCenter);
    illustration->hide();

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
    methods->setDividers(ui::Edges(Qt::TopEdge) | Qt::BottomEdge);
    column->addWidget(methods);
    auto *grid = new QGridLayout(methods);
    const int gap = notice::headingGap;
    grid->setContentsMargins(gap, spacing::section, gap, spacing::section);
    grid->setHorizontalSpacing(gap);
    grid->setVerticalSpacing(0);
    grid->setRowMinimumHeight(1, gap);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(2, 1);
    scan = label(methods, "transferScan", strings::get("transfer.scan"), chrome::descriptionText,
                 true);
    manual = label(methods, "transferManual", strings::get("transfer.manual"),
                   chrome::descriptionText, true);
    grid->addWidget(scan, 0, 0);
    grid->addWidget(manual, 0, 2);
    auto *rule = new PairingDivider(strings::get("transfer.or"), methods);
    rule->setObjectName("transferOr");
    ui::setTreeLook(rule, ui::looks::font(chrome::captionText, true));
    rule->setFixedWidth(3 * int(chrome::captionText));
    divider = rule;
    grid->addWidget(divider, 0, 1, 4, 1);
    // Keep the caption outside the row shared by the QR code and manual pairing.
    qr = new QLabel(methods);
    qr->setObjectName("transferQr");
    qr->setAlignment(Qt::AlignCenter);
    grid->addWidget(qr, 2, 0);
    noPin = label(methods, "transferNoPin", strings::get("transfer.no_pin"), chrome::captionText);
    grid->addWidget(noPin, 3, 0);

    details = new QWidget(methods);
    auto *browser = new QVBoxLayout(details);
    browser->setContentsMargins(0, 0, 0, 0);
    browser->setSpacing(gap);
    browser->addStretch();
    browser->addWidget(label(methods, "transferOpen", strings::get("transfer.address"),
                             chrome::descriptionText));
    address = label(methods, "transferAddress", {}, chrome::descriptionText, true);
    address->setWordWrap(false);
    browser->addWidget(address);
    shortcut = label(methods, "transferShortcut", {}, chrome::descriptionText, true);
    shortcut->setWordWrap(false);
    browser->addWidget(shortcut);
    shortcut->hide();
    browser->addSpacing(gap);
    browser->addWidget(label(methods, "transferPinPrompt", strings::get("transfer.pin"),
                             chrome::descriptionText));
    code = new PinLabel(methods);
    code->setObjectName("transferCode");
    code->setFixedHeight(ui::px(74));
    auto pinFont = ui::captionFont(notice::titleText);
    pinFont.setBold(true);
    code->setFont(pinFont);
    ui::setTreeLook(code, ui::looks::font(notice::titleText, true).typeface(ui::Face::Chrome));
    browser->addWidget(code);
    browser->addStretch();
    grid->addWidget(details, 2, 2);

    auto *progress = new ui::Panel(connection);
    progress->setDividers(Qt::BottomEdge);
    auto *summaryRows = new QVBoxLayout(progress);
    summaryRows->setContentsMargins(chrome::inset, spacing::section, chrome::inset,
                                    spacing::section);
    summaryRows->setSpacing(gap);
    status = label(progress, "transferStatus", {}, notice::descriptionText, true);
    summaryRows->addWidget(status);
    summaryRows->addWidget(
            label(progress, "transferDestination",
                  privateShelf ? strings::get("transfer.private") : strings::get("transfer.public"),
                  chrome::descriptionText));
    column->addWidget(progress);
    auto *downloads = new ui::DescribedOption(strings::get("transfer.allow_downloads"),
                                              strings::get("transfer.download_note"), connection);
    downloads->setObjectName("transferDownloads");
    auto look = downloads->presentation();
    look.indicator = ui::DescribedOption::Indicator::Square;
    look.wrapLabel = true;
    look.horizontalInset = chrome::inset;
    look.indicatorSize = { chrome::checkSize, chrome::checkSize };
    look.labelPixels = chrome::descriptionText;
    look.descriptionPixels = chrome::captionText;
    look.minimumRowHeight = chrome::optionHeight;
    downloads->setPresentation(look);
    downloads->setChecked(false);
    connect(downloads, &QCheckBox::toggled, this, [this](bool on) {
        if (downloadsChanged)
            downloadsChanged(on);
    });
    column->addWidget(downloads);
    note = label(connection, "transferExperimental", strings::get("transfer.experimental"),
                 chrome::captionText);
    ui::setTreeLook(note, ui::looks::font(chrome::captionText).slanted());
    static_cast<ui::InterfaceLabel *>(note)->setBalancedWrapping(true);
    column->addWidget(note);
    card()->rows()->addWidget(connection);
    connection->hide();
    finish = ui::makeModalButton(card(), { strings::get("common.done"), "transferDone" }, true);
    card()->adaptiveActions({ finish });
    connect(finish, &QPushButton::clicked, this, [this] {
        if (done) {
            finish->setEnabled(false);
            const auto action = done;
            action();
        }
    });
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
        instructions->setText(strings::get("transfer.instructions"));
        address->setText(state.url);
        code->setText(state.code);
        illustration->show();
        modules = transferQr(state.qrUrl);
        scan->setVisible(!modules.isNull());
        noPin->setVisible(!modules.isNull());
        divider->setVisible(!modules.isNull());
        auto *grid = static_cast<QGridLayout *>(manual->parentWidget()->layout());
        grid->setColumnStretch(0, modules.isNull() ? 0 : 1);
        qr->setVisible(!modules.isNull());
        connection->show();
    }
    shortcut->setText(state.localUrl);
    shortcut->setVisible(!state.localUrl.isEmpty());
    const bool receiving = !state.receiving.isEmpty();
    finish->setText(receiving ? strings::get("transfer.stop") : strings::get("common.done"));
    status->setText(receiving                ? strings::get("transfer.receiving")
                            : state.received ? summary(state)
                                             : strings::get("transfer.waiting"));
    fitConnection();
}

void TransferDialog::fitConnection()
{
    const int margin = 2 * int(ui::metrics::notice::sideClearance);
    const int wide = qMax(1, width() - margin);
    const int addressWidth = qMax(ui::interfaceTextWidth(address->text(), address->font()),
                                  ui::interfaceTextWidth(shortcut->text(), shortcut->font()));
    const bool compact = height() <= ui::px(1100);
    const bool shortScreen = height() < ui::px(920);
    const bool narrow = !modules.isNull()
            && (width() < ui::px(920) || (width() < 900 && height() > width())
                || wide < 2 * addressWidth + divider->width() + ui::px(64));
    auto *grid = static_cast<QGridLayout *>(manual->parentWidget()->layout());
    if (narrow != stacked) {
        stacked = narrow;
        grid->removeWidget(manual);
        grid->removeWidget(details);
        grid->setColumnStretch(2, stacked ? 0 : 1);
        grid->setRowMinimumHeight(4, stacked ? ui::px(10) : 0);
        grid->addWidget(manual, stacked ? 5 : 0, stacked ? 0 : 2);
        grid->addWidget(details, stacked ? 6 : 2, stacked ? 0 : 2);
    }
    divider->setVisible(!stacked && !modules.isNull());
    illustration->setVisible(!compact && !stacked);
    if (stacked) {
        grid->setRowMinimumHeight(1, ui::px(4));
        details->layout()->setSpacing(ui::px(4));
        code->setFixedHeight(ui::px(58));
    } else {
        grid->setRowMinimumHeight(1, ui::metrics::notice::headingGap);
        details->layout()->setSpacing(ui::metrics::notice::headingGap);
        code->setFixedHeight(ui::px(74));
    }
    const int pad = ui::px(shortScreen || stacked ? 6 : compact ? 12 : 24);
    const int inset = ui::metrics::chrome::inset;
    illustration->parentWidget()->layout()->setContentsMargins(inset, pad, inset, pad);
    manual->parentWidget()->layout()->setContentsMargins(ui::px(12), pad, ui::px(12), pad);
    auto *rows = static_cast<QVBoxLayout *>(status->parentWidget()->layout());
    rows->setDirection(shortScreen && !stacked ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    rows->setContentsMargins(inset, pad, inset, pad);
    note->setContentsMargins(inset, pad, inset, pad);
    const int cardWidth = qMin(wide,
                               qMax(ui::px(shortScreen       ? 1280
                                                   : compact ? 1000
                                                             : 840),
                                    2 * addressWidth + divider->width() + ui::px(64)));
    if (!modules.isNull()) {
        const int limit = stacked ? qMin(cardWidth - ui::px(40), ui::px(compact ? 164 : 225))
                                  : qMin(ui::px(shortScreen       ? 165
                                                        : compact ? 220
                                                                  : 308),
                                         (cardWidth - divider->width() - ui::px(64)) / 2);
        const int side = modules.width() * qMax(1, limit / modules.width());
        if (qr->sizeHint().width() != side)
            qr->setPixmap(QPixmap::fromImage(modules.scaled(side, side)));
    }
    card()->fitToWidth(cardWidth);
    centerCard();
}

void TransferDialog::resizeEvent(QResizeEvent *event)
{
    if (modules.isNull())
        ModalOverlay::resizeEvent(event);
    else
        fitConnection();
}

void TransferDialog::message(const QString &text, bool closing)
{
    connection->hide();
    illustration->hide();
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
    ModalOverlay::hideEvent(event);
    const auto stop = hidden;
    if (stop)
        stop();
}
} // namespace kobalt::library
