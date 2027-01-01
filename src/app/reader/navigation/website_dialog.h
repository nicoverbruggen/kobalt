#pragma once
#include "app/reader/panels/reading_card.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/paging.h"
#include "ui/dialogs/choice_modal.h"
#include "engine/links.h"
#include <QUrl>
#include <QAbstractScrollArea>
#include "ui/controls/paged_text.h"

class QTextEdit;

namespace kobalt {
class WebsiteDialog : public ui::ChoiceModal
{
public:
    explicit WebsiteDialog(QWidget *parent);
    void open(const QString &target);
    std::function<bool()> browserAvailable;
    std::function<bool(const QUrl &)> openBrowser;

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    QString destination;
    QLabel *address = nullptr, *error;
    QTextEdit *selectableAddress = nullptr;
    QAbstractScrollArea *scroll = nullptr;
    QPushButton *confirm;
    void arrange();
};
} // namespace kobalt
