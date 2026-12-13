#pragma once
#include <QHBoxLayout>
#include <QVBoxLayout>
#include "ui/style/look.h"
#include "ui/style/private_text.h"

namespace kobalt::ui {
// Rows own spacing and caption geometry; panels supply actions and values.
QHBoxLayout *horizontalRow();
QHBoxLayout *labeledRow(QWidget *parent, QVBoxLayout *rows, const QString &label,
                        const QString &detail = {}, const QString &detailName = {});
} // namespace kobalt::ui
