#pragma once
#include "app/reader/controllers/debug_diagnostics_controller.h"
#include <functional>
#include <memory>

class QVBoxLayout;
class QWidget;

namespace kobalt {
struct ReaderDevelopment;
enum class SimulatedRadios;

namespace ui {
class CaptionButton;
class DescribedOption;
class RadioList;
} // namespace ui

namespace reader {
class Connections;

class DebugPage
{
public:
    DebugPage() = default;
    DebugPage(const DebugPage &) = delete;
    DebugPage &operator=(const DebugPage &) = delete;

    void build(QWidget *page, QVBoxLayout *rows, bool radioSimulation);
    // Qt owns the controls. Each binding owns the connections and pending
    // results for one reader. Detach before releasing the reader's services.
    void bind(const storage::Paths &paths, const ReaderDevelopment &development,
              Connections &connections, std::function<void(bool)> askCacheEviction);
    void detach();
    void show(bool debugMode);

    using RadioChosen = std::function<void(SimulatedRadios)>;
    std::function<void(SimulatedRadios, RadioChosen)> showRadioHosts;
    std::function<void(bool)> connectionsChanged;
    static void populateRadioHosts(ui::RadioList *choices);

    void showDiagnostics(bool enabled, bool switchable);
    void showDevice(const QString &version, const QString &cores);
    void showFacts(const QString &firmware, const QString &storage, const QString &log);

private:
    std::unique_ptr<DebugDiagnosticsController> diagnostics;
    ui::CaptionButton *evictBookCacheButton = nullptr, *clearCachesButton = nullptr,
                      *clearDiagnosticLogButton = nullptr;
    ui::DescribedOption *detailedDiagnosticsOption = nullptr;
    ui::CaptionButton *debugVersionButton = nullptr, *debugQtButton = nullptr,
                      *debugFirmwareButton = nullptr, *debugCoresButton = nullptr,
                      *debugStorageButton = nullptr;
    ui::CaptionButton *radioHostButton = nullptr;
    ui::DescribedOption *slowRadiosOption = nullptr;
};
} // namespace reader
} // namespace kobalt
