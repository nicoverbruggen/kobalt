#include "opening_dialog.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/back_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/controls/brand_icon.h"
#include "ui/dialogs/modal_action.h"
#include "ui/dialogs/modal_content.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "support/strings.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include <QResizeEvent>
#include <QShowEvent>
#include <QHideEvent>
#include <QLocale>
#include <QTimer>
#include "ui/style/metrics.h"
#include "platform/api/display_refresh.h"
#include "support/qt_compat.h"
#include <QApplication>
#include <QPointer>
#include <QProgressBar>
#include <QPainter>
#include <QFontMetricsF>
#include <QScreen>
#include <functional>
#include "support/reading_density.h"

namespace kobalt::opening {
// A pressed-paper track and an ink bar. The width truncates, as the bar that
// a style sheet drew did.
class OpeningProgress final : public QProgressBar
{
public:
    using QProgressBar::QProgressBar;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), ui::toneColor(this, ui::Tone::Pressed));
        const qint64 range = qint64(maximum()) - minimum();
        if (range <= 0)
            return;
        const int fill = int(width() * (double(qint64(value()) - minimum()) / range));
        if (fill > 0)
            painter.fillRect(QRect(0, 0, fill, height()), ui::toneColor(this, ui::Tone::Ink));
    }
};

class OpeningDialog::OpeningRedirect final : public QWidget
{
public:
    explicit OpeningRedirect(QWidget *parent) : QWidget(parent)
    {
        setObjectName("openingRedirect");
        hide();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        ui::paintOpeningIcon(painter, ui::ControlIcon::Redirect, rect(),
                             palette().color(QPalette::WindowText));
    }
};

OpeningDialog::OpeningDialog(QWidget *background, bool dark, PresentationFactory makePresentation,
                             bool embedded, bool cancellable)
    : QDialog(background, embedded ? Qt::SubWindow : Qt::Dialog | Qt::FramelessWindowHint),
      presentation(makePresentation(this)),
      embedded(embedded),
      cancellable(cancellable)
{
    Q_ASSERT(presentation);
    // Start as a child. Creating a dialog under an embedded reader first
    // leaves a separate graphics proxy even after clearing its window flag.
    setObjectName("opening");
    setProperty("kobalt_touch_window", true);
    setWindowModality(embedded ? Qt::NonModal : Qt::ApplicationModal);
    ui::WidgetTheme::setDark(this, dark);
    setAutoFillBackground(true);
    QPalette colors = palette();
    colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
    setPalette(colors);
    platform::textRefresh(this);
}

void OpeningDialog::prepareCancel()
{
    if (cancel)
        return;
    cancel = new ui::BackButton(QString(), this);
    cancel->setObjectName("openingCancel");
    cancel->setAccessibleName(strings::get("common.cancel"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    namespace navigation = ui::metrics::navigation;
    cancel->setGeometry(navigation::backLeft, navigation::headingTop, navigation::height,
                        navigation::height);
    auto cancelLook = ui::Look().bare().filled(ui::Tone::Paper).inked(ui::Tone::Ink);
    cancelLook.pressed.fill = ui::Tone::Pressed;
    ui::setLook(cancel, cancelLook);
    cancel->setVisible(cancellable);
}

void OpeningDialog::showSlowOpening()
{
    delayed = true;
    hintTimer.stop();
    hint->setText(QLocale().toUpper(strings::get("opening.may_take_a_while")));
    progress->show();
}

void OpeningDialog::prepareControls(const QJsonObject &preferences, OpeningControls controls)
{
    if (progress) {
        if (controls == OpeningControls::Slow && !fallback)
            showSlowOpening();
        return;
    }
    const bool dark = preferences.value("dark_mode").toBool(false);
    if (!embedded)
        ui::setInterfaceAddedWeight(preferences.value("ui_added_weight").toInt());
    ui::WidgetTheme::setDark(this, dark);
    const auto paletteId = embedded ? ui::interfacePalette(parentWidget()) : QString();
    setProperty("kobalt_palette", paletteId);
    QPalette colors = ui::readerPalette(palette(), dark, paletteId);
    colors.setColor(QPalette::Midlight, ui::themeColors(this).openingTrack);
    setPalette(colors);
    setFont(ui::interfaceFont());
    ui::styleRoot(this);
    brand = new ui::InterfaceLabel(strings::get("app.wordmark"), this);
    brand->setObjectName("openingBrand");
    brand->setAlignment(Qt::AlignCenter);
    brand->setHidden(!cover.isNull());
    label = new ui::InterfaceLabel(strings::get("opening.loading"), this);
    label->setObjectName("openingLabel");
    label->setAlignment(Qt::AlignCenter);
    redirect = new OpeningRedirect(this);
    progress = new OpeningProgress(this);
    progress->setObjectName("openingProgress");
    progress->setRange(0, 100);
    progress->setValue(0);
    progress->setTextVisible(false);
    // Font capitalization does not reach this dialog's labels, so set the
    // caption's capitals in the text itself.
    hint = new ui::InterfaceLabel(QLocale().toUpper(strings::get("opening.may_take_a_while")),
                                  this);
    hint->setObjectName("openingHint");
    hint->setAlignment(Qt::AlignCenter);
    hint->setText(QLocale().toUpper(reopening ? strings::get("opening.reopening")
                                              : strings::get("opening.preparing")));
    hintTimer.setSingleShot(true);
    hintTimer.setTimerType(Qt::PreciseTimer);
    connect(&hintTimer, &QTimer::timeout, this, [this] {
        if (isVisible()) {
            delayed = true;
            hint->setText(QLocale().toUpper(strings::get("opening.may_take_a_while")));
        }
    });
    prepareCancel();
    for (auto *widget : findChildren<QWidget *>())
        platform::textRefresh(widget);
    platform::textRefresh(this);
    painted = false;
    layoutWidgets();
    if (controls == OpeningControls::Slow)
        showSlowOpening();
    else
        progress->setVisible(controls == OpeningControls::Standard);
    if (isVisible()) {
        brand->setVisible(cover.isNull());
        label->show();
        hint->show();
        cancel->setVisible(cancellable);
        if (controls == OpeningControls::Standard)
            hintTimer.start(ui::metrics::opening::hintDelayMilliseconds);
        update();
    }
}

void OpeningDialog::setCover(const QImage &thumbnail)
{
    if (fallback || thumbnail.isNull())
        return;
    cover = thumbnail;
    if (brand)
        brand->hide();
    update();
}

void OpeningDialog::setProgress(int percent)
{
    auto *bar = progress;
    if (!bar)
        return;
    const int value = qMax(bar->value(), percent);
    if (bar->value() == value)
        return;
    // QProgressBar can repaint synchronously. Let this event-loop pass
    // finish so later progress or closing can replace obsolete values.
    const bool updates = bar->updatesEnabled();
    if (updates)
        bar->setUpdatesEnabled(false);
    bar->setValue(value);
    if (updates)
        bar->setUpdatesEnabled(true);
}

void OpeningDialog::showProgress(int percent)
{
    auto *bar = progress;
    if (!bar)
        return;
    const int before = bar->value();
    setProgress(percent);
    if (bar->value() != before && bar->isVisible())
        bar->repaint();
}

void OpeningDialog::showFallback(OpeningFallback state, const QString &readerBrand)
{
    if (!progress)
        prepareControls(qt::object({ { "dark_mode", ui::WidgetTheme::locallyDark(this) } }));
    fallback = true;
    automatic = state == OpeningFallback::Protected || state == OpeningFallback::Remembered;
    const bool protectedBook = state == OpeningFallback::Protected;
    hintTimer.stop();
    progress->setVisible(automatic);
    if (automatic)
        setProgress(progress->maximum());
    redirect->setVisible(automatic);
    cancel->hide();
    if (automatic) {
        label->setText(readerBrand.isEmpty()
                               ? strings::get("opening.native")
                               : strings::get("opening.native_brand").arg(readerBrand));
        const auto hintText = protectedBook ? strings::get("opening.protected")
                : readerBrand.isEmpty()     ? strings::get("opening.remembered")
                                        : strings::get("opening.remembered_brand").arg(readerBrand);
        hint->setText(QLocale().toUpper(hintText));
    } else {
        label->setText(strings::get("opening.failed"));
    }
    hint->setVisible(automatic);
    brand->setVisible(automatic && cover.isNull());
    label->setVisible(automatic);
    if (automatic) {
        if (failureDialog)
            failureDialog->hide();
    } else {
        auto *dialog = failure(state, readerBrand);
        dialog->show();
        dialog->raise();
        dialog->setFocus();
    }
    layoutWidgets();
    if (!automatic)
        update();
}

void OpeningDialog::afterFirstPaint(std::function<void()> callback)
{
    if (painted) {
        scheduleAfterPaint(std::move(callback));
    } else {
        firstPaint = std::move(callback);
    }
}

void OpeningDialog::setReopening()
{
    reopening = true;
    if (hint && !fallback && !delayed)
        hint->setText(QLocale().toUpper(strings::get("opening.reopening")));
}

void OpeningDialog::refreshFonts()
{
    setFont(ui::interfaceFont());
    ui::restyleTree(this);
    layoutWidgets();
    ui::refreshInterfaceText(this);
}

void OpeningDialog::reject()
{
    if (embedded)
        emit rejected();
    else
        QDialog::reject();
}

void OpeningDialog::accept()
{
    if (!fallback || !parentWidget()) {
        QDialog::accept();
        return;
    }
    presentation->acceptHandoff(*this, [this] { QDialog::accept(); });
}

void OpeningDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (!progress) {
        prepareCancel();
        platform::textRefresh(cancel);
    }
    if (progress && !fallback) {
        hint->show();
        if (!delayed && !progress->isHidden())
            hintTimer.start(ui::metrics::opening::hintDelayMilliseconds);
    }
}

void OpeningDialog::hideEvent(QHideEvent *event)
{
    hintTimer.stop();
    QDialog::hideEvent(event);
}

void OpeningDialog::paintEvent(QPaintEvent *event)
{
    QDialog::paintEvent(event);
    namespace opening = ui::metrics::opening;
    QPainter painter(this);
    // Nickel's Qt5 stylesheet paints dialogs white even with a dark palette.
    painter.fillRect(rect(), palette().color(QPalette::Window));
    if (!painted) {
        painted = true;
        if (firstPaint) {
            scheduleAfterPaint(std::move(firstPaint));
        }
    }
    if (!progress) {
        ui::paintBrandSplash(painter, QRectF(rect()).center(), scale(),
                             ui::WidgetTheme::locallyDark(this) ? Qt::white : Qt::black);
        return;
    }
    // Only the logo uses the measured text lift.
    painter.translate(origin() + QPointF(0, cover.isNull() ? lift : 0));
    painter.scale(scale(), scale());
    const auto ink = palette().color(QPalette::WindowText);
    if (fallback && !automatic)
        return;
    if (cover.isNull()) {
        ui::paintBrandIcon(painter, opening::icon, ink);
    } else {
        QRectF target(QPointF(),
                      QSizeF(cover.size()).scaled(opening::cover.size(), Qt::KeepAspectRatio));
        target.moveCenter(opening::cover.center());
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(target, cover);
    }
}

void OpeningDialog::resizeEvent(QResizeEvent *event)
{
    QDialog::resizeEvent(event);
    layoutWidgets();
}

void OpeningDialog::layoutWidgets()
{
    if (!progress)
        return;
    namespace opening = ui::metrics::opening;
    const auto place = [this](QWidget *widget, const QRectF &rect) {
        widget->setGeometry(placed(rect, lift));
    };
    const auto textStyle = [this](QLabel *widget, qreal pixels, bool italic, int minimum = 1) {
        const auto font = ui::brandFont(qMax(minimum, qRound(pixels * scale())), italic);
        widget->setFont(font);
        ui::setLook(widget,
                    ui::Look()
                            .typeface(ui::Face::Named, font.family())
                            .size(font.pixelSize())
                            .strong(false)
                            .slanted(italic)
                            .filled(ui::Tone::Paper)
                            .inked(ui::Tone::Ink));
    };
    textStyle(brand, opening::brandText, false);
    const bool phone = isPhoneScreen(size(), ui::density());
    textStyle(label, !fallback || automatic ? opening::labelText : opening::failureText,
              !fallback || automatic, phone && (!fallback || automatic) ? int(ui::px(32)) : 1);
    // A caption in capitals, like the reader's other captions.
    ui::captionLabel(hint, qMax(phone ? int(ui::px(22)) : 1, qRound(opening::hintText * scale())));
    lift = centringLift();
    place(hint, opening::hint);
    progress->setFixedHeight(qMax(1, qRound(opening::progress.height() * scale())));
    place(brand, fallback && !automatic ? opening::failureBrand : opening::brand);
    place(label, fallback && !automatic ? opening::failureLabel : opening::label);
    place(progress, opening::progress);
    if (phone) {
        for (auto *text : { label, hint }) {
            auto bounds = text->geometry();
            // On a landscape phone the minimum font size can outgrow
            // the caption width, with empty space on either side.
            bounds.setLeft(qMin(bounds.left(), int(ui::px(24))));
            bounds.setRight(width() - 1 - bounds.left());
            const int height = qMax(bounds.height(), ui::interfaceLineHeight(text->font()));
            bounds.setTop(bounds.center().y() - height / 2);
            bounds.setHeight(height);
            text->setGeometry(bounds);
        }
    }

    if (automatic) {
        const int gap = qMax(1, qRound(opening::handoffGap * scale()));
        int iconSize = label->font().pixelSize();
        const int padding = 2 * qMax(1, qRound(2 * scale()));
        int textWidth = ui::interfaceTextWidth(label->text(), label->font()) + padding;
        const int available = width() - 2 * qMax(1, qRound(16 * scale()));
        if (textWidth + gap + iconSize > available) {
            const int pixels =
                    qMax(1, int(iconSize * qreal(available - gap) / (textWidth + iconSize)));
            textStyle(label, pixels / scale(), true);
            iconSize = label->font().pixelSize();
            textWidth = ui::interfaceTextWidth(label->text(), label->font()) + padding;
        }
        while (ui::interfaceTextWidth(hint->text(), hint->font()) > hint->width()
               && hint->font().pixelSize() > 1)
            ui::captionLabel(hint, hint->font().pixelSize() - 1);
        auto row = label->geometry();
        row.setWidth(iconSize + gap + textWidth);
        row.moveCenter(QPoint(width() / 2, row.center().y()));
        redirect->setGeometry(row.left(),
                              row.center().y() - iconSize / 2
                                      + qRound(opening::handoffIconDrop * scale()),
                              iconSize, iconSize);
        label->setGeometry(row.left() + iconSize + gap, row.top(), textWidth, row.height());
    }
}

ui::ChoiceModal *OpeningDialog::failure(OpeningFallback state, const QString &brand)
{
    if (failureDialog)
        return failureDialog;
    const bool damaged = state == OpeningFallback::Damaged;
    const bool storageFailure =
            state == OpeningFallback::Storage || state == OpeningFallback::Space || damaged;
    const auto storageDetail = damaged        ? strings::get("opening.database_damaged_detail")
            : state == OpeningFallback::Space ? strings::get("opening.database_space_detail")
                                              : strings::get("opening.storage_failed_detail");
    const auto detail = state == OpeningFallback::Resources
            ? strings::get("opening.resources_detail")
            : brand.isEmpty() ? strings::get("opening.failed_detail")
                              : strings::get("opening.failed_detail_brand").arg(brand);
    failureDialog = new ui::ChoiceModal(
            this,
            { storageFailure ? storageDetail : detail,
              storageFailure ? strings::get("opening.storage_failed")
                             : strings::get("opening.failed"),
              {} },
            damaged ? ui::ModalAction{ strings::get("recovery.start_fresh"), "openingStartFresh" }
                    : ui::ModalAction{ strings::get("opening.go_back"), "openingBack" },
            { strings::get("opening.try_native"), "openingNative" });
    failureDialog->setObjectName("openingFailure");
    connect(failureDialog->primaryButton(), &QPushButton::clicked, this, &QDialog::accept);
    if (damaged) {
        connect(failureDialog->secondaryButton(), &QPushButton::clicked, this,
                [this] { done(startFreshResult); });
        // Both buttons act. Going back needs a way out too.
        failureDialog->dismissed = [this] { reject(); };
    } else
        connect(failureDialog->secondaryButton(), &QPushButton::clicked, this, &QDialog::reject);
    for (auto *widget : failureDialog->findChildren<QWidget *>())
        platform::textRefresh(widget);
    platform::textRefresh(failureDialog);
    return failureDialog;
}

void OpeningDialog::scheduleAfterPaint(std::function<void()> callback)
{
    kobalt::qt::later(0, this, [this, callback = std::move(callback)]() mutable {
        if (isVisible())
            callback();
        else {
            // A direct book launch can be backgrounded between paint and
            // dispatch. Resume the opening on its next visible paint.
            painted = false;
            firstPaint = std::move(callback);
        }
    });
}

QRect OpeningDialog::placed(const QRectF &rect, qreal shift) const
{
    const auto offset = origin() + QPointF(0, shift);
    const auto factor = scale();
    return { qRound(offset.x() + rect.x() * factor), qRound(offset.y() + rect.y() * factor),
             qRound(rect.width() * factor), qRound(rect.height() * factor) };
}

qreal OpeningDialog::centringLift() const
{
    namespace opening = ui::metrics::opening;
    if (fallback && !automatic)
        return 0;
    const qreal top = opening::icon.top();
    const QFontMetricsF metrics(hint->font());
    const qreal hintBaseline =
            opening::hint.center().y() * scale() + (metrics.ascent() - metrics.descent()) / 2;
    return (height() - (2 * origin().y() + top * scale() + hintBaseline)) / 2;
}

qreal OpeningDialog::scale() const
{
    return qMin(width() / ui::metrics::opening::referenceWidth,
                height() / ui::metrics::opening::referenceHeight);
}

QPointF OpeningDialog::origin() const
{
    return { (width() - ui::metrics::opening::referenceWidth * scale()) / 2,
             (height() - ui::metrics::opening::referenceHeight * scale()) / 2 };
}
} // namespace kobalt::opening
