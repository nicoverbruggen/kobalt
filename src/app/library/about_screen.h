#pragma once
#include "ui/controls/panel.h"
#include "platform/api/reader_update.h"

class QPushButton;

namespace kobalt {
class AboutPage;
class UpdateSettingsModal;
class Acknowledgments;

namespace ui {
class CellButton;
class PagerBar;
} // namespace ui

namespace library {
// Library presentation keeps system bars, safe areas and navigation in its host.
class AboutScreen final : public ui::Panel
{
public:
    explicit AboutScreen(QWidget *parent, CheckForUpdate check = {},
                         UpdateChannelPreference preference = {},
                         const QStringList &providerIds = {});
    void open();
    void dismiss();
    void pageButton(int direction);

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;

private:
    ui::CellButton *back;
    QLabel *title;
    QWidget *viewport;
    AboutPage *content;
    UpdateSettingsModal *updates = nullptr;
    ui::PagerBar *pager;
    Acknowledgments *credits;
    int page = 0;
    void arrange();
};
} // namespace library
} // namespace kobalt
