#pragma once
#include "platform/api/reader_update.h"

namespace kobalt::android {
void checkAndroidUpdate(UpdateChannel channel, UpdateCheckMode mode, UpdateOffer done);
}
