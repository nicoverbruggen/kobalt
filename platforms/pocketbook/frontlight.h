#pragma once
#include "platform/api/light_controls.h"
#include <memory>

namespace kobalt::pocketbook {
std::unique_ptr<LightControls> frontlight();
}
