#include "platform/api/loopback.h"
#include <cerrno>

namespace kobalt::platform {
bool configureLoopback(int *error)
{
    // The device OS owns its interfaces. The resource server can use its existing loopback.
    if (error)
        *error = ENOTSUP;
    return false;
}
} // namespace kobalt::platform
