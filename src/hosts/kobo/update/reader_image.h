#pragma once
#include "manifest.h"
#include <QByteArray>
#include <QString>
#include <memory>

class QTemporaryDir;

namespace kobalt::update {
std::unique_ptr<QTemporaryDir> verifiedImage(const QString &directory, int qtMajor, QString &error);
}
