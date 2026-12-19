#pragma once
#include "platform/api/reader_host_services.h"

namespace kobalt::kindle {
class Device;
int pageButtonDirection(int key);
QString userDictionaries(const QString &config);
ReaderHostServices readerServices(std::shared_ptr<Device> device, const QString &config);
} // namespace kobalt::kindle
