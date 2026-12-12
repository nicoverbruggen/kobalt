#pragma once
#include "platform/api/reader_host_services.h"

namespace kobalt::kindle {
class Device;
int pageButtonDirection(int key);
ReaderHostServices readerServices(std::shared_ptr<Device> device);
} // namespace kobalt::kindle
