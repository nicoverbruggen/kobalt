#include "reader_orientation.h"

#include "support/qt_compat.h"

#include <QScreen>

namespace kobalt {
namespace {
Qt::ScreenOrientation validOrientation(int value,
                                       Qt::ScreenOrientation fallback = Qt::PortraitOrientation)
{
    switch (value) {
    case Qt::PortraitOrientation:
    case Qt::LandscapeOrientation:
    case Qt::InvertedPortraitOrientation:
    case Qt::InvertedLandscapeOrientation:
        return static_cast<Qt::ScreenOrientation>(value);
    default:
        return fallback;
    }
}

Qt::ScreenOrientation orientationAxis(Qt::ScreenOrientation orientation)
{
    switch (orientation) {
    case Qt::PortraitOrientation:
    case Qt::InvertedPortraitOrientation:
        return Qt::PortraitOrientation;
    case Qt::LandscapeOrientation:
    case Qt::InvertedLandscapeOrientation:
        return Qt::LandscapeOrientation;
    default:
        return Qt::PrimaryOrientation;
    }
}
#ifndef KOBALT_NO_SENSORS
Qt::ScreenOrientation readingOrientation(const QOrientationReading *reading)
{
    switch (reading->orientation()) {
    case QOrientationReading::TopUp:
        return Qt::PortraitOrientation;
    case QOrientationReading::TopDown:
        return Qt::InvertedPortraitOrientation;
    case QOrientationReading::LeftUp:
        return Qt::LandscapeOrientation;
    case QOrientationReading::RightUp:
        return Qt::InvertedLandscapeOrientation;
    default:
        return Qt::PrimaryOrientation;
    }
}
#endif
} // namespace

Qt::ScreenOrientation shownOrientation(const QScreen *screen)
{
    if (!screen)
        return Qt::PrimaryOrientation;
    const auto orientation = screen->orientation();
    return orientation == Qt::PrimaryOrientation ? screen->primaryOrientation() : orientation;
}

ReaderOrientation::ReaderOrientation(QOrientationSensor *sensor,
                                     std::function<void(Qt::ScreenOrientation)> turn,
                                     std::function<void(bool)> rotationOwnership,
                                     std::function<bool()> nativeRotationAllowed)
    : rotationOwnership(std::move(rotationOwnership)),
      nativeRotationAllowed(std::move(nativeRotationAllowed)),
#ifndef KOBALT_NO_SENSORS
      sensor(sensor),
#endif
      turn(std::move(turn))
{
#ifdef KOBALT_NO_SENSORS
    Q_ASSERT(!sensor);
    Q_UNUSED(sensor);
#endif
    // The member timer belongs to this object and has a name, so tests can
    // check and run it instead of waiting for it.
    debounce.setParent(this);
    debounce.setObjectName("orientationDebounce");
    debounce.setSingleShot(true);
    debounce.setInterval(250);
    connect(&debounce, &QTimer::timeout, this, [this] { deliver(); });
}

ReaderOrientation::~ReaderOrientation()
{
    stop();
}

void ReaderOrientation::configure(const QJsonObject &settings)
{
    manualOrientation = validOrientation(settings.value("orientation").toInt());
    lockedOrientation = sensor
            ? validOrientation(settings.value("locked_orientation").toInt(), Qt::PrimaryOrientation)
            : Qt::PrimaryOrientation;
    if (sensor) {
        manualOrientation = orientationAxis(manualOrientation);
    }
    const bool automatic = settings.value("auto_rotate").toBool(false);
    applyConfiguredOrientation(automatic);
    setAutomatic(automatic);
}

void ReaderOrientation::applyConfiguredOrientation(bool automatic)
{
    if (!active || frozen)
        return;
    if (locked()) {
        if (currentOrientation != lockedOrientation)
            requestTurn(lockedOrientation);
    } else if (!sensor
               || (!automatic && orientationAxis(currentOrientation) != manualOrientation)) {
        requestTurn(manualOrientation);
    }
}

void ReaderOrientation::start(Qt::ScreenOrientation orientation)
{
    if (active) {
        // Wake can arrive before the sleep view hides the reader. Native PIN
        // rotation may still have changed the screen while we were frozen.
        if (frozen) {
            frozen = false;
            apply(currentOrientation);
        }
        return;
    }
    const bool waking = sleeping;
    if (!waking) {
        nativeOrientation = orientation;
        heldOrientation = Qt::PrimaryOrientation;
#ifndef KOBALT_NO_SENSORS
        latestReading = QOrientationReading::Undefined;
#endif
        latestTimestamp = 0;
    }
    sleeping = false;
    frozen = false;
    active = true;
    if (rotationOwnership) {
        rotationOwnership(true);
    }
    // Quarter-turn sleep restores Nickel's geometry in currentOrientation.
    // freeze() kept the reading orientation separately, so waking does not
    // need another sensor sample to restore it.
    auto initial = waking ? heldOrientation : Qt::PrimaryOrientation;
#ifndef KOBALT_NO_SENSORS
    if (sensor) {
        if (!waking) {
            sensor->addFilter(this);
        }
        const auto *reading = sensor->isActive() ? sensor->reading() : nullptr;
        // Sleep and PIN samples must not replace the saved reading orientation.
        if (reading && !waking) {
            heldOrientation = readingOrientation(reading);
            latestReading = reading->orientation();
            latestTimestamp = reading->timestamp();
            initial = heldOrientation;
        }
    }
#endif
    const auto shown = waking ? currentOrientation : orientation;
    const auto preferred = locked() ? lockedOrientation : manualOrientation;
    apply(permits(initial) ? initial : permits(shown) ? shown : preferred);
    if (sensor) {
        startSensor();
    }
}

void ReaderOrientation::reconcileShown(Qt::ScreenOrientation shown)
{
    if (active && !frozen && rotationOwnership && shown != Qt::PrimaryOrientation && !permits(shown)
        && permits(currentOrientation)) {
        // Compare the target with the actual screen so a visible reader can
        // lay out a quarter turn before it replaces the page.
        const auto target = currentOrientation;
        currentOrientation = shown;
        requestTurn(target);
    }
}

void ReaderOrientation::stop(bool keepForSleep)
{
    if (keepForSleep) {
        freeze();
    }
    if (!active) {
        // A hidden reader can close before waking. It still owes Nickel the
        // orientation saved at the first start(), even after releasing input.
        if (sleeping && !keepForSleep) {
            sleeping = false;
#ifndef KOBALT_NO_SENSORS
            if (sensor) {
                sensor->removeFilter(this);
            }
#endif
            if (nativeOrientation != Qt::PrimaryOrientation) {
                apply(nativeOrientation);
            }
        }
        return;
    }
#ifndef KOBALT_NO_SENSORS
    const bool handback =
            !keepForSleep && !frozen && sensor && !startedSensor && sensor->isActive();
#endif
    active = false;
    debounce.stop();
    pending = Qt::PrimaryOrientation;
#ifndef KOBALT_NO_SENSORS
    if (sensor) {
        if (!keepForSleep) {
            sensor->removeFilter(this);
        }
        if (startedSensor) {
            sensor->stop();
        }
    }
#endif
    startedSensor = false;
    // A half turn keeps the sleep image's geometry. A quarter turn must give
    // Nickel its original geometry back before relinquishing rotation.
    sleeping = keepForSleep;
    const bool sameAxis = orientationAxis(currentOrientation) == orientationAxis(nativeOrientation);
    frozen = keepForSleep;
    if (nativeOrientation != Qt::PrimaryOrientation && (!sleeping || !sameAxis)) {
        apply(nativeOrientation);
    }
#ifndef KOBALT_NO_SENSORS
    if (handback && sensor && sensor->isActive() && latestReading >= QOrientationReading::TopUp
        && latestReading <= QOrientationReading::RightUp) {
        // Rejected samples never reached the borrowed sensor's cache or its
        // native owner. Publish the final sample once, after restoring the
        // native screen mask. Waiting for another movement leaves Home in the
        // opening orientation even when the device is now held upside down.
        if (auto *reading = sensor->reading()) {
            reading->setOrientation(latestReading);
            reading->setTimestamp(latestTimestamp);
            QMetaObject::invokeMethod(sensor.data(), "readingChanged", Qt::DirectConnection);
        }
    }
#endif
    if (rotationOwnership) {
        rotationOwnership(false);
    }
}

void ReaderOrientation::freeze()
{
    if (!active || frozen) {
        return;
    }
    frozen = true;
    debounce.stop();
    pending = Qt::PrimaryOrientation;
    heldOrientation = currentOrientation;
}

void ReaderOrientation::rotate()
{
    if (frozen || locked())
        return;
    setAutomatic(false);
    manualOrientation = currentOrientation == Qt::InvertedLandscapeOrientation
            ? Qt::PortraitOrientation
            : static_cast<Qt::ScreenOrientation>(int(currentOrientation) * 2);
    if (active && !frozen) {
        requestTurn(manualOrientation);
    }
}

bool ReaderOrientation::setAutomatic(bool enabled)
{
    debounce.stop();
    pending = Qt::PrimaryOrientation;
    automaticRotation = enabled && sensor;
    if (active && !frozen && sensor && !startSensor())
        return false;
    if (active && !frozen && sensor) {
        follow();
    }
    return !enabled || automaticRotation;
}

void ReaderOrientation::toggleLock()
{
    if (!active || frozen || (!sensor && !locked()))
        return;
    lockedOrientation = locked() ? Qt::PrimaryOrientation : currentOrientation;
    applyConfiguredOrientation(automaticRotation);
    follow();
}
#ifndef KOBALT_NO_SENSORS
bool ReaderOrientation::startSensor()
{
    if (sensor->isActive()) {
        return true;
    }
    startedSensor = sensor->start();
    if (!startedSensor) {
        automaticRotation = false;
    }
    return startedSensor;
}
#else
bool ReaderOrientation::startSensor()
{
    return false;
}
#endif
void ReaderOrientation::setBlocked(bool value)
{
    blocked = value;
    if (!blocked && pending != Qt::PrimaryOrientation && !debounce.isActive())
        debounce.start(0);
}
#ifndef KOBALT_NO_SENSORS
bool ReaderOrientation::filter(QOrientationReading *reading)
{
    if (sleeping || frozen) {
        if (!nativeRotationAllowed || !nativeRotationAllowed())
            return false;
        // Keep the reader's held angle, but hand back the latest PIN angle
        // if the reader closes before the next sensor sample.
        latestReading = reading->orientation();
        latestTimestamp = reading->timestamp();
        return true;
    }
    if (!active) {
        return true;
    }
    heldOrientation = readingOrientation(reading);
    latestReading = reading->orientation();
    latestTimestamp = reading->timestamp();
    follow();
    // Nickel keeps its connection. Final close releases the filter.
    return false;
}
#endif
bool ReaderOrientation::permits(Qt::ScreenOrientation orientation) const
{
    if (orientation == Qt::PrimaryOrientation)
        return false;
    if (locked())
        return orientation == lockedOrientation;
    if (!sensor)
        return orientation == manualOrientation;
    return automaticRotation || orientation == manualOrientation
            || orientationAxis(orientation) == manualOrientation;
}

void ReaderOrientation::follow()
{
    if (!permits(heldOrientation) || heldOrientation == currentOrientation) {
        pending = Qt::PrimaryOrientation;
        debounce.stop();
    } else if (heldOrientation != pending) {
        // Repeated samples at the same angle must not postpone the turn.
        pending = heldOrientation;
        debounce.start(250);
    }
}

void ReaderOrientation::deliver()
{
    if (!active || frozen || !sensor || blocked || pending == Qt::PrimaryOrientation)
        return;
    const auto orientation = pending;
    pending = Qt::PrimaryOrientation;
    requestTurn(orientation);
}

void ReaderOrientation::requestTurn(Qt::ScreenOrientation value)
{
    if (!prepareQuarterTurn || orientationAxis(value) == orientationAxis(currentOrientation)) {
        apply(value);
        return;
    }
    // Compare new sensor readings with the accepted turn while layout runs.
    currentOrientation = value;
    prepareQuarterTurn([guard = QPointer<ReaderOrientation>(this), value] {
        if (guard && guard->active && !guard->frozen && guard->currentOrientation == value)
            guard->turn(value);
    });
}

QJsonObject ReaderOrientation::settings() const
{
    return kobalt::qt::object({ { "orientation", int(manualOrientation) },
                                { "auto_rotate", automaticRotation },
                                { "locked_orientation", int(lockedOrientation) } });
}
} // namespace kobalt
