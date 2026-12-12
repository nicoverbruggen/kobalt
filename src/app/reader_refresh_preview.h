#pragma once
#include <QRegion>
#include <functional>

namespace kobalt {
// The desktop simulator borrows this from the current reader for one frame.
class ReaderRefreshPreview
{
public:
    virtual ~ReaderRefreshPreview() = default;
    std::function<void(QRegion)> previewDirectDamage;
    virtual void cancelSweepInput() = 0;
    virtual bool sweeping() const = 0;
    // The final sweep paint can reach the host after the animation has stopped.
    virtual bool takePreviewSweepFrame() = 0;
    // Consume only for a strong refresh. The region is in reader coordinates.
    virtual QRegion takeStrongPageTurnDamage() = 0;
};
} // namespace kobalt
