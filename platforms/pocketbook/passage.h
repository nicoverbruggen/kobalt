#pragma once

#include <QString>
#include <QVector>

namespace kobalt::pocketbook {
// PBReader stores point CFIs in explorer-3.db. Each even step selects an
// element. An odd final step selects its surrounding text chunk.
struct PassageStep
{
    int index;
    QString id;

    bool operator==(const PassageStep &other) const
    {
        return index == other.index && id == other.id;
    }
};

struct Passage
{
    QVector<PassageStep> package, content;
    int offset = -1;
    static Passage parse(const QString &location);
    QString chapter(const QByteArray &opf, const QString &opfPath) const;
};
} // namespace kobalt::pocketbook
