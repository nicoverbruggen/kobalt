#pragma once
#include <QGraphicsProxyWidget>
#include <QKeyEvent>
#include <QLineEdit>
#include "ui/style/fonts.h"

namespace kobalt::ui {
class QueryEdit final : public QLineEdit
{
public:
    explicit QueryEdit(QWidget *parent = nullptr);

protected:
    void keyReleaseEvent(QKeyEvent *event) override;
};

void clearQueryFocus(QLineEdit *query);
} // namespace kobalt::ui
