#pragma once
#include "app/reader_interface.h"
#include "ui/dialogs/choice_modal.h"

namespace kobalt {
std::unique_ptr<ReaderOpeningView> createOpening(QWidget *background,
                                                 const QJsonObject &preferences,
                                                 PresentationFactory presentation);
// The host sizes this loading view and handles system Back itself.
std::unique_ptr<ReaderOpeningView> createEmbeddedOpening(QWidget *parent,
                                                         PresentationFactory presentation,
                                                         bool deferred = false,
                                                         bool cancellable = false);
// Show the centered logo and Cancel without building the progress controls.
std::unique_ptr<ReaderOpeningView> createOpeningSurface(QWidget *parent, bool dark,
                                                        PresentationFactory presentation);

} // namespace kobalt
