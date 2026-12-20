#include "strings.h"

namespace kobalt::strings {
const Entry *entries(int *count)
{
    static const Entry values[] = {
#include <kobalt_strings.inc>
    };
    *count = sizeof(values) / sizeof(values[0]);
    return values;
}
} // namespace kobalt::strings
