#pragma once
#include "platform/api/keyboard_controller.h"
#include "ui/controls/panel.h"
#include <QStringList>
#include <QVector>

namespace kobalt::ui {
class TextField;
class CaptionButton;
class CellButton;
class PagerBar;
} // namespace kobalt::ui

namespace kobalt::reader {
enum class SettingsPage;

class SettingsSearch final : public ui::Panel
{
public:
    SettingsSearch(QWidget *parent, const KeyboardFactory &keyboard,
                   const std::function<void(QWidget *)> &prepare);

    void addEntry(SettingsPage page, const QString &path, const QString &name, const QString &title,
                  const QString &description = {});
    void addPage(SettingsPage page, const QString &path, QWidget *content);
    QWidget *markResult(QWidget *row);
    void open(const QList<SettingsPage> &pages);
    std::function<void(SettingsPage)> indexPage;
    void dismiss();
    std::function<void()> closed;
    std::function<void(SettingsPage, const QString &)> selected;

protected:
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

private:
    struct Entry
    {
        SettingsPage page;
        QString name, title, path;
        QStringList titleWords, descriptionWords, pathWords;
    };

    QVector<Entry> entries;
    QList<SettingsPage> pending;
    unsigned generation = 0;
    QVector<int> matches;
    int first = 0, perPage = 1;
    ui::Panel *heading;
    ui::TextField *query;
    ui::CellButton *clear;
    QLabel *message;
    ui::PagerBar *pager;
    QVector<ui::CaptionButton *> rows;
    std::unique_ptr<KeyboardController> keyboard;
    std::function<void(QWidget *)> prepare;

    void indexNextPage(unsigned current);
    void filter();
    void arrange();
    void endEditing();
};
} // namespace kobalt::reader
