#pragma once
#include "app/reader_interface.h"
#include "ui/dialogs/choice_modal.h"

namespace kobalt {
std::unique_ptr<ReaderOpeningView> createOpening(QWidget *background,
                                                 const QJsonObject &preferences,
                                                 PresentationFactory presentation);
// The standalone host sizes this loading view and handles system Back itself.
std::unique_ptr<ReaderOpeningView> createEmbeddedOpening(QWidget *parent,
                                                         PresentationFactory presentation);
// Paint the centered logo without fonts, images or controls until prepareControls().
std::unique_ptr<ReaderOpeningView> createOpeningSurface(QWidget *parent, bool dark,
                                                        PresentationFactory presentation);

} // namespace kobalt
