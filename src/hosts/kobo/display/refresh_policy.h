#pragma once
#include <QByteArray>
#include <QWidget>
#include "refresh_overrides.h"
#include "framebuffer_driver.h"

namespace kobalt {
enum class RefreshBackend { Unknown, Imx, Mtk };

inline RefreshBackend refreshBackend(QWidget *reader)
{
    // Native scope tests provide a backend without opening a framebuffer.
    const auto *selected = dynamic_cast<const RefreshDriverOverride *>(reader);
    const auto &driver =
            selected && !selected->driver.isEmpty() ? selected->driver : framebufferDriver();
    if (mtkFramebuffer(driver))
        return RefreshBackend::Mtk;
    if (imxFramebuffer(driver))
        return RefreshBackend::Imx;
    return RefreshBackend::Unknown;
}
} // namespace kobalt
