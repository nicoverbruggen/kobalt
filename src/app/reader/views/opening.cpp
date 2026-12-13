#include "ui/controls/buttons.h"
#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include "ui/controls/panels.h"
#include "ui/dialogs/modals.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "support/strings.h"
#include "opening.h"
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

namespace kobalt {
namespace {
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

class OpeningRedirect final : public QWidget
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

class OpeningDialog final : public QDialog
{
public:
    OpeningDialog(QWidget *background, bool dark, PresentationFactory makePresentation,
                  bool embedded)
        : QDialog(background, embedded ? Qt::SubWindow : Qt::Dialog | Qt::FramelessWindowHint),
          presentation(makePresentation(this)),
          embedded(embedded)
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

    void prepareControls(const QJsonObject &preferences)
    {
        if (progress)
            return;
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
        hint->setText(QLocale().toUpper(strings::get("opening.preparing")));
        hintTimer.setSingleShot(true);
        hintTimer.setTimerType(Qt::PreciseTimer);
        connect(&hintTimer, &QTimer::timeout, this, [this] {
            if (isVisible()) {
                delayed = true;
                hint->setText(QLocale().toUpper(strings::get("opening.may_take_a_while")));
            }
        });
        cancel = new ui::BackButton(QString(), this);
        cancel->setObjectName("openingCancel");
        cancel->setAccessibleName(strings::get("common.cancel"));
        cancel->setVisible(!embedded);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        for (auto *widget : findChildren<QWidget *>())
            platform::textRefresh(widget);
        platform::textRefresh(this);
        painted = false;
        layoutWidgets();
        if (isVisible()) {
            brand->setVisible(cover.isNull());
            label->show();
            progress->show();
            hint->show();
            cancel->setVisible(!embedded);
            hintTimer.start(ui::metrics::opening::hintDelayMilliseconds);
            update();
        }
    }

    void setCover(const QImage &thumbnail)
    {
        if (fallback || thumbnail.isNull())
            return;
        cover = thumbnail;
        if (brand)
            brand->hide();
        update();
    }

    void setProgress(int percent)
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

    // Sets the bar and paints it at once. Each opening step is its own
    // refresh. The last step must reach the screen before showing the reader
    // keeps the main thread busy, and an event-loop pass would let the
    // reader's background work start first.
    void showProgress(int percent)
    {
        auto *bar = progress;
        if (!bar)
            return;
        const int before = bar->value();
        setProgress(percent);
        if (bar->value() != before && bar->isVisible())
            bar->repaint();
    }

    void showFallback(OpeningFallback state, const QString &readerBrand)
    {
        if (!progress)
            prepareControls(qt::object({ { "dark_mode", ui::WidgetTheme::locallyDark(this) } }));
        fallback = true;
        automatic = state == OpeningFallback::Protected || state == OpeningFallback::Remembered;
        storageFailure = state == OpeningFallback::Storage;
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
                    : readerBrand.isEmpty()
                    ? strings::get("opening.remembered")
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
            auto *dialog = failure(readerBrand);
            dialog->show();
            dialog->raise();
            dialog->setFocus();
        }
        layoutWidgets();
        if (!automatic)
            update();
    }

    void afterFirstPaint(std::function<void()> callback)
    {
        if (painted) {
            scheduleAfterPaint(std::move(callback));
        } else {
            firstPaint = std::move(callback);
        }
    }

    void setReopening()
    {
        if (hint && !fallback && !delayed)
            hint->setText(QLocale().toUpper(strings::get("opening.reopening")));
    }

    void refreshFonts()
    {
        setFont(ui::interfaceFont());
        ui::restyleTree(this);
        layoutWidgets();
        ui::refreshInterfaceText(this);
    }

    void reject() override
    {
        if (embedded)
            emit rejected();
        else
            QDialog::reject();
    }

    void accept() override
    {
        if (!fallback || !parentWidget()) {
            QDialog::accept();
            return;
        }
        presentation->acceptHandoff(*this, [this] { QDialog::accept(); });
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QDialog::showEvent(event);
        if (progress && !fallback) {
            hint->show();
            hintTimer.start(ui::metrics::opening::hintDelayMilliseconds);
        }
    }

    void hideEvent(QHideEvent *event) override
    {
        hintTimer.stop();
        QDialog::hideEvent(event);
    }

    void paintEvent(QPaintEvent *event) override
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

    void resizeEvent(QResizeEvent *event) override
    {
        QDialog::resizeEvent(event);
        layoutWidgets();
    }

    void layoutWidgets()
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
        ui::captionLabel(hint,
                         qMax(phone ? int(ui::px(22)) : 1, qRound(opening::hintText * scale())));
        lift = centringLift();
        place(hint, opening::hint);
        progress->setFixedHeight(qMax(1, qRound(opening::progress.height() * scale())));
        place(brand, fallback && !automatic ? opening::failureBrand : opening::brand);
        place(label, fallback && !automatic ? opening::failureLabel : opening::label);
        place(progress, opening::progress);
        if (phone) {
            for (auto *text : { label, hint }) {
                auto bounds = text->geometry();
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
        namespace navigation = ui::metrics::navigation;
        cancel->setGeometry(navigation::backLeft, navigation::headingTop, navigation::height,
                            navigation::height);
        auto cancelLook = ui::Look().bare().filled(ui::Tone::Paper).inked(ui::Tone::Ink);
        cancelLook.pressed.fill = ui::Tone::Pressed;
        ui::setLook(cancel, cancelLook);
    }

private:
    // Most openings never fail. Laying out this card's text before the first
    // paint delayed every loading screen, so it is built on first use.
    ui::ChoiceModal *failure(const QString &brand)
    {
        if (failureDialog)
            return failureDialog;
        const auto detail = brand.isEmpty()
                ? strings::get("opening.failed_detail")
                : strings::get("opening.failed_detail_brand").arg(brand);
        failureDialog = new ui::ChoiceModal(
                this,
                { storageFailure ? strings::get("opening.storage_failed_detail") : detail,
                  storageFailure ? strings::get("opening.storage_failed")
                                 : strings::get("opening.failed"),
                  {} },
                { strings::get("opening.go_back"), "openingBack" },
                { strings::get("opening.try_native"), "openingNative" });
        failureDialog->setObjectName("openingFailure");
        connect(failureDialog->primaryButton(), &QPushButton::clicked, this, &QDialog::accept);
        connect(failureDialog->secondaryButton(), &QPushButton::clicked, this, &QDialog::reject);
        for (auto *widget : failureDialog->findChildren<QWidget *>())
            platform::textRefresh(widget);
        platform::textRefresh(failureDialog);
        return failureDialog;
    }

    void scheduleAfterPaint(std::function<void()> callback)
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

    // A rectangle in reference units, in pixels on this screen.
    QRect placed(const QRectF &rect, qreal shift) const
    {
        const auto offset = origin() + QPointF(0, shift);
        const auto factor = scale();
        return { qRound(offset.x() + rect.x() * factor), qRound(offset.y() + rect.y() * factor),
                 qRound(rect.width() * factor), qRound(rect.height() * factor) };
    }

    // Centre the group from the logo to the baseline of the hint.
    qreal centringLift() const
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

    qreal scale() const
    {
        return qMin(width() / ui::metrics::opening::referenceWidth,
                    height() / ui::metrics::opening::referenceHeight);
    }

    QPointF origin() const
    {
        return { (width() - ui::metrics::opening::referenceWidth * scale()) / 2,
                 (height() - ui::metrics::opening::referenceHeight * scale()) / 2 };
    }

    QImage cover;
    qreal lift = 0;
    bool delayed = false;
    QProgressBar *progress = nullptr;
    QLabel *brand = nullptr;
    QLabel *label = nullptr;
    QLabel *hint = nullptr;
    OpeningRedirect *redirect = nullptr;
    ui::ChoiceModal *failureDialog = nullptr;
    bool storageFailure = false;
    bool fallback = false, automatic = false;
    std::unique_ptr<WindowPresentation> presentation;
    const bool embedded;
    QTimer hintTimer;
    ui::Button *cancel = nullptr;
    bool painted = false;
    std::function<void()> firstPaint;
};

class OpeningView final : public ReaderOpeningView
{
public:
    OpeningView(QWidget *background, const QJsonObject &preferences,
                PresentationFactory presentation, bool embedded = false, bool deferred = false)
        : dialog(new OpeningDialog(background, preferences.value("dark_mode").toBool(false),
                                   std::move(presentation), embedded))
    {
        if (!deferred)
            dialog->prepareControls(preferences);
        if (embedded)
            return;
        auto *screen = QGuiApplication::primaryScreen();
        dialog->setGeometry(screen->geometry());
        QObject::connect(screen, &QScreen::geometryChanged, dialog,
                         [window = dialog](const QRect &geometry) {
                             if (window)
                                 window->setGeometry(geometry);
                         });
    }

    ~OpeningView() override
    {
        if (dialog) {
            dialog->hide();
            dialog->deleteLater();
        }
    }

    QDialog *window() const override { return dialog; }

    void showFallback(OpeningFallback state, const QString &brand) override
    {
        if (dialog)
            dialog->showFallback(state, brand);
    }

    void setCover(const QImage &thumbnail) override
    {
        if (dialog)
            dialog->setCover(thumbnail);
    }

    void setProgress(int percent) override
    {
        if (dialog)
            dialog->setProgress(percent);
    }

    void showProgress(int percent) override
    {
        if (dialog)
            dialog->showProgress(percent);
    }

    void afterFirstPaint(std::function<void()> callback) override
    {
        if (dialog) {
            dialog->afterFirstPaint(std::move(callback));
        }
    }

    void setReopening() override
    {
        if (dialog)
            dialog->setReopening();
    }

    void prepareControls(const QJsonObject &preferences) override
    {
        if (dialog)
            dialog->prepareControls(preferences);
    }

    void refreshFonts() override
    {
        if (dialog) {
            dialog->refreshFonts();
        }
    }

private:
    QPointer<OpeningDialog> dialog;
};
} // namespace

std::unique_ptr<ReaderOpeningView>
createOpening(QWidget *background, const QJsonObject &preferences, PresentationFactory presentation)
{
    return std::make_unique<OpeningView>(background, preferences, std::move(presentation));
}

std::unique_ptr<ReaderOpeningView> createEmbeddedOpening(QWidget *parent,
                                                         PresentationFactory presentation)
{
    QJsonObject preferences;
    preferences["dark_mode"] = ui::darkTheme(parent);
    return std::make_unique<OpeningView>(parent, preferences, std::move(presentation), true);
}

std::unique_ptr<ReaderOpeningView> createOpeningSurface(QWidget *parent, bool dark,
                                                        PresentationFactory presentation)
{
    QJsonObject preferences;
    preferences["dark_mode"] = dark;
    return std::make_unique<OpeningView>(parent, preferences, std::move(presentation), false, true);
}

SaveErrorView::SaveErrorView(QWidget *parent)
    : ui::ChoiceModal(parent,
                      { strings::get("sleep.reading_time_failed_detail"),
                        strings::get("sleep.reading_time_failed"),
                        {} },
                      { strings::get("closing.return"), "sleepSaveReturn" },
                      { strings::get("sleep.retry_save"), "sleepSaveRetry" })
{
    setObjectName("sleepSaveError");
}

namespace {
QString closeNowDetail(ReaderBrand brand)
{
    switch (brand) {
    case ReaderBrand::Kobo:
        return strings::get("closing.close_now_detail_kobo");
    case ReaderBrand::Tolino:
        return strings::get("closing.close_now_detail_tolino");
    default:
        return strings::get("closing.close_now_detail");
    }
}

ui::ModalContent saveErrorContent(SaveErrorView::Cause cause, const QString &error, bool retried,
                                  bool savedLocally, ReaderBrand nativeBrand)
{
    using Cause = SaveErrorView::Cause;
    ui::ModalContent content;
    switch (cause) {
    case Cause::Settings:
        content.title = strings::get("reader.settings_write_error");
        content.description = strings::get("reader.settings_write_error_description");
        break;
    case Cause::TimedOut:
        content.title = strings::get("closing.timeout");
        content.description = strings::get("closing.timeout_detail");
        break;
    case Cause::Failed:
        content.title = strings::get("closing.failed");
        content.description = strings::get("closing.failed_detail");
        break;
    }
    if (!error.isEmpty())
        content.description += "\n\n" + error;
    if (retried)
        content.description += "\n\n" + strings::get("closing.quit_warning");
    else if (savedLocally)
        content.description += "\n\n" + closeNowDetail(nativeBrand);
    return content;
}
} // namespace

SaveErrorView::SaveErrorView(QWidget *parent, const QString &error, bool retried, Cause cause,
                             bool savedLocally, ReaderBrand nativeBrand)
    : ui::ChoiceModal(parent, saveErrorContent(cause, error, retried, savedLocally, nativeBrand),
                      { strings::get("closing.return"), "closeSaveReturn" },
                      { strings::get("closing.retry"), "closeSaveRetry" })
{
    setObjectName("closeSaveError");
    if (retried || savedLocally) {
        quit = ui::makeModalButton(
                card(),
                { strings::get(retried ? "closing.quit" : "closing.close_now"), "closeSaveQuit" },
                false);
        quit->ensurePolished();
        quit->setFixedHeight(ui::metrics::chrome::actionHeight);
        card()->rows()->addWidget(quit);
    }
}

} // namespace kobalt
