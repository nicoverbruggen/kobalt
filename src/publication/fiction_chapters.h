#pragma once
#include "book_provider.h"
#include <QXmlStreamReader>

namespace kobalt {
class FictionChapters
{
public:
    explicit FictionChapters(const BookRequest &request);
    static std::unique_ptr<native::PublicationEndpoint>
    restore(const BookRequest &request, const QByteArray &fingerprint, BookInspection *inspection);
    ~FictionChapters();
    void setLanguage(const QString &language);
    bool body(const QXmlStreamReader &xml, const QStringList &path, const char *widths);
    bool image(const QString &id, const QString &type, const QByteArray &data, bool last);
    std::unique_ptr<native::PublicationEndpoint>
    finish(const BookPreview &metadata, const QString &cover, BookInspection *inspection);

private:
    struct Data;
    std::unique_ptr<Data> d;
};
} // namespace kobalt
