#pragma once
#include <QOrientationSensor>

namespace kobalt::pocketbook {
class OrientationSensor final : public QOrientationSensor
{
    Q_OBJECT
public:
    using QOrientationSensor::QOrientationSensor;
    static OrientationSensor *create(QObject *parent);

signals:
    void foregrounded();
};
} // namespace kobalt::pocketbook
