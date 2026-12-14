#include "platform/api/reader_orientation.h"
#include "hosts/pocketbook/orientation.h"
#include "hosts/pocketbook/qpa/panel_orientation.h"
#include <QCoreApplication>
#include <QVariant>
#include <cstdio>
#include <cstdlib>

namespace {
int sensorAngle = 0;
int panelAngle = 0;

class Input final : public QObject
{
    Q_OBJECT
public:
    void send(int angle)
    {
        setProperty("orientation", angle);
        emit orientationSample(angle);
    }

signals:
    void orientationSample(int angle);
    void backgrounded();
};

void require(bool ok, const char *message)
{
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}
} // namespace

int QueryGSensor()
{
    return 1;
}

int GetGSensorOrientation()
{
    return sensorAngle;
}

int GetOrientation()
{
    return panelAngle;
}

void SetOrientation(int angle)
{
    panelAngle = angle;
}

// Replay InkView events on either side of the reader's wake notification.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    Input input;
    app.setProperty("kobalt.inkviewInput", QVariant::fromValue(static_cast<QObject *>(&input)));
    auto *sensor = kobalt::pocketbook::OrientationSensor::create(&app);
    require(sensor, "PocketBook sensor is available");
    auto shown = Qt::PortraitOrientation;
    kobalt::ReaderOrientation rotation(sensor, [&](Qt::ScreenOrientation value) { shown = value; });
    rotation.start(shown);
    auto *timer = rotation.findChild<QTimer *>("orientationDebounce");
    require(timer, "Reader has a rotation timer");
    const auto settle = [timer] {
        if (timer->isActive()) {
            timer->stop();
            QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection);
        }
    };
    rotation.stop();
    sensorAngle = 3;
    rotation.start(shown);
    settle();
    require(shown == Qt::InvertedPortraitOrientation,
            "Reopening polls again until InkView sends its first event");
    sensorAngle = 0;
    input.send(0);
    settle();
    sensorAngle = 3;
    input.send(3);
    settle();
    require(shown == Qt::InvertedPortraitOrientation, "Reader turned before sleep");
    // InkView can turn the framebuffer itself before delivering the foreground event.
    emit input.backgrounded();
    rotation.freeze();
    panelAngle = 3;
    require(pocketbook::restorePanelOrientation(), "Clearing the panel requires a full repaint");
    require(!pocketbook::restorePanelOrientation(), "A second foreground event keeps the frame");
    rotation.start(shown);
    emit sensor->foregrounded();
    settle();
    require(shown == Qt::InvertedPortraitOrientation && panelAngle == 0,
            "With buttons on the left only Kobalt should apply the half turn");
    sensorAngle = 0;
    input.send(0);
    settle();
    require(shown == Qt::PortraitOrientation && panelAngle == 0,
            "Turning the buttons back to the right needs no landscape detour");
    sensorAngle = 3;
    input.send(3);
    settle();
    emit input.backgrounded();
    rotation.freeze();
    sensorAngle = 0;
    input.send(0);
    input.send(3); // A queued stale event overwrites the cached upright event.
    rotation.start(shown);
    emit sensor->foregrounded();
    settle();
    require(shown == Qt::PortraitOrientation,
            "Wake recovers the upright event received during sleep");
    input.send(0);
    input.send(3);
    input.send(3);
    settle();
    require(shown == Qt::PortraitOrientation,
            "A stale inverted event after wake keeps the page upright");
    rotation.stop();
    rotation.start(shown);
    settle();
    require(shown == Qt::PortraitOrientation, "Reopening a book cannot replay a rejected event");
    sensorAngle = 3;
    input.send(3);
    settle();
    require(shown == Qt::InvertedPortraitOrientation, "A real grip change still turns the page");
    emit input.backgrounded();
    rotation.freeze();
    sensorAngle = 0; // No event corroborates this wake-time poll.
    rotation.start(shown);
    emit sensor->foregrounded();
    settle();
    require(shown == Qt::InvertedPortraitOrientation,
            "An uncorroborated wake poll keeps the page direction");
    sensorAngle = -1;
    input.send(0);
    settle();
    require(shown == Qt::PortraitOrientation,
            "Event-only rotation resumes when polling is unavailable");
    sensorAngle = 3;
    input.send(3);
    settle();
    rotation.toggleLock();
    emit input.backgrounded();
    rotation.freeze();
    sensorAngle = 0;
    input.send(0);
    rotation.start(shown);
    emit sensor->foregrounded();
    settle();
    require(shown == Qt::InvertedPortraitOrientation, "Wake preserves an exact direction lock");
    rotation.stop();
    require(shown == Qt::PortraitOrientation, "Closing restores the original menu direction");
    rotation.configure({});
    sensorAngle = 3;
    input.send(3);
    rotation.start(shown);
    settle();
    require(shown == Qt::InvertedPortraitOrientation,
            "Reopening follows a real turn made in the Library");
}

#include "pocketbook_orientation.moc"
