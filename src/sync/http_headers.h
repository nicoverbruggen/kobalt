#pragma once
#include <QString>
#include <QVector>

namespace kobalt::kosync {
struct HttpHeader
{
    QString name, value;
};

using HttpHeaders = QVector<HttpHeader>;
} // namespace kobalt::kosync
