#pragma once
#include <QImage>
#include <QRegion>
#include <QTimer>
#include <QVariantAnimation>
#include <functional>

class QComboBox;
class QLabel;
class QStackedWidget;

namespace kobalt {
class FileReaderController;
}

namespace kobalt::standalone {
class WidgetCanvas;
} // namespace kobalt::standalone

namespace kobalt::desktop {
enum PanelPreview { NoSimulation, Kaleido, Carta1300 };

// The window owns the simulation and its controls. The controller replaces
// its reader on each opening, so resolve the current one at capture time.
class RefreshSimulation final : public QObject
{
public:
    RefreshSimulation(QObject *window, FileReaderController &controller,
                      standalone::WidgetCanvas *canvas, QComboBox *picker,
                      std::function<bool()> canPresent);
    void changeProfile(QStackedWidget *stack, const std::function<void()> &applyLibraryTheme);
    void readerOpened();
    void clear();
    void capture();

private:
    FileReaderController &controller;
    standalone::WidgetCanvas *canvas;
    QComboBox *refreshPreviewPicker;
    std::function<bool()> canPresent;
    QLabel *refreshFlash;
    enum class Waveform { Immediate, Ui, Direct, Text, Strong, Cleanup };

    struct RefreshUpdate
    {
        Waveform waveform = Waveform::Immediate;
        QRegion region;
        QRegion damage;
    };

    QVariantAnimation refreshTransition;
    RefreshUpdate submittedRefresh, waitingRefresh, activeRefresh;
    QImage displayedFrame, renderedFrame, refreshSource, refreshTarget;
    QRegion pendingDirectRefresh, dragRefreshArea;
    QTimer captureRefreshTimer;
    bool capturingRefresh = false;
    int refreshStep = -1;
    bool refreshPreviewActive() const;
    void previewRefresh(const QRegion &damage);
    void startRefresh();
    void showRefreshStep(qreal progress);
    void presentRefresh(const QImage &image, const QRegion &region);
};
} // namespace kobalt::desktop
