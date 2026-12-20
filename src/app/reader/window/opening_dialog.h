#pragma once
#include "app/reader_interface.h"
#include <QTimer>
#include "ui/dialogs/choice_modal.h"
#include "ui/controls/buttons/button.h"
#include <QDialog>
#include <QProgressBar>
#include <QLabel>

namespace kobalt::opening {
class OpeningDialog final : public QDialog
{
    class OpeningRedirect;

public:
    OpeningDialog(QWidget *background, bool dark, PresentationFactory makePresentation,
                  bool embedded, bool cancellable);

    void prepareControls(const QJsonObject &preferences,
                         OpeningControls controls = OpeningControls::Standard);

    void setCover(const QImage &thumbnail);

    void setProgress(int percent);

    // Sets the bar and paints it at once. Each opening step is its own
    // refresh. The last step must reach the screen before showing the reader
    // keeps the main thread busy, and an event-loop pass would let the
    // reader's background work start first.
    void showProgress(int percent);

    void showFallback(OpeningFallback state, const QString &readerBrand);

    void afterFirstPaint(std::function<void()> callback);

    void setReopening();

    void refreshFonts();

    void reject() override;

    void accept() override;

protected:
    void showEvent(QShowEvent *event) override;

    void hideEvent(QHideEvent *event) override;

    void paintEvent(QPaintEvent *event) override;

    void resizeEvent(QResizeEvent *event) override;

    void layoutWidgets();

private:
    // Most openings never fail. Laying out this card's text before the first
    // paint delayed every loading screen, so it is built on first use.
    ui::ChoiceModal *failure(OpeningFallback state, const QString &brand);

    void prepareCancel();
    void showSlowOpening(const QJsonObject &preferences);
    void scheduleAfterPaint(std::function<void()> callback);

    // A rectangle in reference units, in pixels on this screen.
    QRect placed(const QRectF &rect, qreal shift) const;

    // Centre the group from the logo to the baseline of the hint.
    qreal centringLift() const;

    qreal scale() const;

    QPointF origin() const;

    QImage cover;
    qreal lift = 0;
    bool delayed = false, reopening = false;
    QProgressBar *progress = nullptr;
    QLabel *brand = nullptr;
    QLabel *label = nullptr;
    QLabel *hint = nullptr;
    OpeningRedirect *redirect = nullptr;
    ui::ChoiceModal *failureDialog = nullptr;
    bool fallback = false, automatic = false;
    std::unique_ptr<WindowPresentation> presentation;
    const bool embedded, cancellable;
    QTimer hintTimer;
    ui::Button *cancel = nullptr;
    bool painted = false;
    std::function<void()> firstPaint;
};
} // namespace kobalt::opening
