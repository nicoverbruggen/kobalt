#pragma once
#include <QByteArray>

namespace kobalt {
// Pewter adds these to the widget it registers as the reader. A reader
// without the mixins uses the device driver and Nickel's hardware queries.
// Supplying ImxCapabilities with both flags off disables both waveforms.
struct RefreshDriverOverride
{
    QByteArray driver;
};

struct ImxCapabilities
{
    bool regal = false, eclipse = false;
};
} // namespace kobalt
