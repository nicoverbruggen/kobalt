#pragma once
#include <QJsonObject>
#include <functional>

class QGraphicsView;
class QWidget;

namespace kobalt {
class ReaderLifecycleController;
struct ReaderHostServices;

namespace scenario {
// Prepare the packaged book before the reader takes input.
struct DeviceRun
{
    bool prepare(const QString &home);
    void start(QWidget &window, ReaderLifecycleController &controller, QGraphicsView &canvas,
               const ReaderHostServices &services, std::function<void(const QString &)> open);

    QString directory, book;
    QJsonObject catalog, header;
};
} // namespace scenario
} // namespace kobalt
