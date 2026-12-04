#include "services.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QOrientationSensor>
#include <QSensorBackend>
#include <QSensorManager>
#include <inkview.h>

namespace kobalt::pocketbook {
namespace {
class OrientationBackend final : public QSensorBackend
{
    Q_OBJECT
public:
    explicit OrientationBackend(QSensor *sensor)
        : QSensorBackend(sensor),
          input(QCoreApplication::instance()->property("kobalt.inkviewInput").value<QObject *>())
    {
        setReading(&reading);
        clock.start();
        // The input object lives in the Qt platform plugin.
        connect(input, SIGNAL(orientationSample(int)), this, SLOT(sample(int)));
    }

    void start() override
    {
        running = true;
        const auto last = input->property("orientation");
        sample(last.isValid() ? last.toInt() : GetGSensorOrientation());
    }

    void stop() override { running = false; }

private slots:

    void sample(int angle)
    {
        if (!running || angle < 0 || angle > 3)
            return;
        static constexpr QOrientationReading::Orientation directions[] = {
            QOrientationReading::TopUp, QOrientationReading::RightUp, QOrientationReading::LeftUp,
            QOrientationReading::TopDown
        };
        reading.setOrientation(directions[angle]);
        reading.setTimestamp(1 + clock.nsecsElapsed() / 1000);
        newReadingAvailable();
    }

private:
    QObject *input;
    QOrientationReading reading;
    QElapsedTimer clock;
    bool running = false;
};

class Factory final : public QSensorBackendFactory
{
    QSensorBackend *createBackend(QSensor *sensor) override
    {
        return new OrientationBackend(sensor);
    }
};
} // namespace

QOrientationSensor *orientationSensor(QObject *parent)
{
    if (QueryGSensor() <= 0
        || !QCoreApplication::instance()->property("kobalt.inkviewInput").value<QObject *>())
        return nullptr;
    static Factory factory;
    const QByteArray id("pocketbook.inkview");
    if (!QSensorManager::isBackendRegistered(QOrientationSensor::sensorType, id))
        QSensorManager::registerBackend(QOrientationSensor::sensorType, id, &factory);
    auto sensor = std::make_unique<QOrientationSensor>(parent);
    sensor->setIdentifier(id);
    return sensor->connectToBackend() ? sensor.release() : nullptr;
}
} // namespace kobalt::pocketbook

#include "orientation.moc"
