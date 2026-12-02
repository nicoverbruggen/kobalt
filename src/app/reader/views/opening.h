#pragma once
#include "app/reader_interface.h"
#include "ui/dialogs/modals.h"

namespace kobalt {
std::unique_ptr<ReaderOpeningView> createOpening(QWidget *background,
                                                 const QJsonObject &preferences,
                                                 PresentationFactory presentation);
// The standalone host sizes this loading view and handles system Back itself.
std::unique_ptr<ReaderOpeningView>
createEmbeddedOpening(QWidget *parent, PresentationFactory presentation, bool showCover = true);
// The plain Kobalt splash of the opening, for a standalone host to show while
// a book closes. It keeps the logo and never shows controls.
std::unique_ptr<ReaderOpeningView> createEmbeddedSplash(QWidget *parent,
                                                        PresentationFactory presentation);
// Paint the centered logo without fonts, images or controls until prepareControls().
std::unique_ptr<ReaderOpeningView> createOpeningSurface(QWidget *parent, bool dark,
                                                        PresentationFactory presentation);

class SaveErrorView final : public ui::ChoiceModal
{
public:
    // A failed reading-time save can be retried while the reader stays open.
    explicit SaveErrorView(QWidget *parent);
    enum class Cause { Failed, TimedOut };
    // A timed-out close can offer to quit once Kobalt has saved its own records.
    SaveErrorView(QWidget *parent, const QString &error, bool retried, Cause cause = Cause::Failed,
                  bool savedLocally = false, ReaderBrand nativeBrand = ReaderBrand::Other);

    QPushButton *quitButton() const { return quit; }

private:
    QPushButton *quit = nullptr;
};

} // namespace kobalt
