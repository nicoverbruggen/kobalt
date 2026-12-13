#pragma once
#include "app/reader/save_error.h"
#include "platform/api/reader_brand.h"
#include "ui/dialogs/choice_modal.h"

namespace kobalt {
class SaveErrorView final : public ui::ChoiceModal
{
public:
    // A failed reading-time save can be retried while the reader stays open.
    explicit SaveErrorView(QWidget *parent);
    SaveErrorView(QWidget *parent, const QString &error, SaveErrorOptions options,
                  ReaderBrand nativeBrand = ReaderBrand::Other);

    QPushButton *quitButton() const { return quit; }

private:
    QPushButton *quit = nullptr;
};
} // namespace kobalt
