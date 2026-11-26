#pragma once
#include "platform/api/reader_host_services.h"

namespace kobalt::desktop {
ReaderHostServices readerHostServices();
PresentationFactory windowPresentation(std::function<bool(const QImage &)> sleepFrame = {});
// Called after the desktop window and its storage writers have closed.
QString removeDesktopProfile(const QString &root);
} // namespace kobalt::desktop
