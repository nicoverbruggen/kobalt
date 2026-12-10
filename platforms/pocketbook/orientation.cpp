#include "orientation.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QVariant>
#include <QSensorBackend>
#include <QSensorManager>
#include <inkview.h>

namespace kobalt::pocketbook {
namespace {
class OrientationBackend final : public QSensorBackend
{
    Q_OBJECT
public:
    explicit OrientationBackend(QSensor *sensor) : QSensorBackend(sensor)
    {
        setReading(&reading);
        clock.start();
        auto *input =
                QCoreApplication::instance()->property("kobalt.inkviewInput").value<QObject *>();
        const auto initial = input->property("orientation");
        if (initial.isValid())
            lastAngle = initial.toInt();
        // The input object lives in the Qt platform plugin.
        connect(input, SIGNAL(orientationSample(int)), this, SLOT(eventSample(int)));
        if (auto *readerSensor = qobject_cast<OrientationSensor *>(sensor)) {
            connect(input, SIGNAL(backgrounded()), this, SLOT(backgrounded()));
            connect(readerSensor, &OrientationSensor::foregrounded, this,
                    &OrientationBackend::resume);
        }
    }

    void start() override
    {
        running = true;
        if (sleepAngles >= 0)
            return;
        publish();
    }

    void stop() override { running = false; }

private slots:

    void backgrounded()
    {
        if (sleepAngles < 0)
            sleepAngles = 0;
    }

    void eventSample(int angle)
    {
        if (angle < 0 || angle > 3)
            return;
        if (sleepAngles >= 0) {
            // InkView can drain several events before Qt delivers the foreground change.
            sleepAngles |= 1 << angle;
            return;
        }
        if (wakeAngle >= 0) {
            const int live = GetGSensorOrientation();
            if (live >= 0 && live <= 3 && angle != live)
                return;
            // Duplicate wake events may precede a stale one. A confirmed change
            // of grip ends the handoff. Firmware without a reading uses events.
            if (angle != wakeAngle || live < 0 || live > 3)
                wakeAngle = -1;
        }
        lastAngle = angle;
        publish();
    }

private:
    void resume()
    {
        if (sleepAngles < 0)
            return;
        wakeAngle = GetGSensorOrientation();
        // A wake-time poll can itself be stale. Use it to select a direction
        // reported during the handoff, otherwise keep the reading orientation.
        if (wakeAngle >= 0 && wakeAngle <= 3 && (sleepAngles & (1 << wakeAngle))) {
            lastAngle = wakeAngle;
            publish();
        }
        sleepAngles = -1;
    }

    void publish()
    {
        if (!running)
            return;
        const int angle = lastAngle >= 0 ? lastAngle : GetGSensorOrientation();
        if (angle < 0 || angle > 3)
            return;
        static constexpr QOrientationReading::Orientation directions[] = {
            QOrientationReading::TopUp, QOrientationReading::RightUp, QOrientationReading::LeftUp,
            QOrientationReading::TopDown
        };
        reading.setOrientation(directions[angle]);
        reading.setTimestamp(1 + clock.nsecsElapsed() / 1000);
        newReadingAvailable();
    }

    QOrientationReading reading;
    QElapsedTimer clock;
    bool running = false;
    int lastAngle = -1, sleepAngles = -1, wakeAngle = -1;
};

class Factory final : public QSensorBackendFactory
{
    QSensorBackend *createBackend(QSensor *sensor) override
    {
        return new OrientationBackend(sensor);
    }
};
} // namespace

OrientationSensor *OrientationSensor::create(QObject *parent)
{
    if (QueryGSensor() <= 0
        || !QCoreApplication::instance()->property("kobalt.inkviewInput").value<QObject *>())
        return nullptr;
    static Factory factory;
    const QByteArray id("pocketbook.inkview");
    if (!QSensorManager::isBackendRegistered(QOrientationSensor::sensorType, id))
        QSensorManager::registerBackend(QOrientationSensor::sensorType, id, &factory);
    auto sensor = std::make_unique<OrientationSensor>(parent);
    sensor->setIdentifier(id);
    return sensor->connectToBackend() ? sensor.release() : nullptr;
}
} // namespace kobalt::pocketbook

#include "orientation.moc"
