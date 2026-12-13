#pragma once
#include "assets/font_catalog.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/paging.h"
#include "ui/controls/options/radio_list.h"
#include <QVariant>
#include <functional>

namespace kobalt::reader {
QString fontSectionLabel(FontSection section);
QVariantList choiceSheetAppearance(QWidget *parent);
QString fontChoiceFamily(const QWidget *option);

class SettingsFontSheet final : public ui::ModalOverlay
{
public:
    explicit SettingsFontSheet(QWidget *parent);

    bool accepts(int count) const;

    void configure(const QString &title, const QVector<ReadingFont> &catalog,
                   const QString &current, const QString &emptyLabel, bool interfaceFonts,
                   bool sideloadedFirst, std::function<void(const QString &)> chosen);

    QString familyFor(const QWidget *option) const;

    void release();

private:
    void resizeEvent(QResizeEvent *event) override;

    void fit(int row);

    void showPage(int page);

    QLabel *heading;
    ui::ListHeader *section;
    ui::RadioList *choices;
    ui::PagerBar *pager;
    QVector<ReadingFont> fonts;
    QVector<QPair<int, int>> pages;
    int firstVisible = 0, cardWidth = 0, rowHeight = 0, columns = 1;
    QSize fittedSize;
    const QVariantList appearance;
};
} // namespace kobalt::reader
