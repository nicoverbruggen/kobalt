#pragma once

#include "platform/api/reader_host_services.h"

namespace kobalt::pocketbook {
QString userDictionaries(const QString &profile);
int physicalPageKey(int direction);
ReaderHostServices services(const QString &profile);
} // namespace kobalt::pocketbook
