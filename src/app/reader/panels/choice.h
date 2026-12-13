#pragma once
#include <QString>
#include <QStringList>
#include <QVector>

namespace kobalt {
// `page` is the zero-based page a chapter starts on, or -1 when it is unknown.
struct Choice
{
    QString label, value, name;
    QString section = {};
    int depth = 0;
    int page = -1;
    QString detail = {};
    bool placeholder = false;
    QStringList fontFiles = {};
    QString labelImage = {};
};
} // namespace kobalt
