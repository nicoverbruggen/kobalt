#pragma once

#include "reading/reading_progress.h"
#include "library/library_store.h"
#include "library/transfer_server.h"
#include <memory>
#include <QString>
#include <QVariantList>

namespace kobalt::pocketbook {
// Only access this snapshot on the profile writer. A later PocketBook edit
// invalidates it, including a deliberate move to an earlier chapter.
class HomeProgress
{
public:
    static void addTransferCaches(library::TransferCatalog &index, const QString &database,
                                  const QString &directory, const QString &internal);
    // Only the EPUB handlers registered with PocketBook use its progress and startup files.
    static bool supportsFileName(const QString &name);
    HomeProgress(QString database, QString book, QString profile);
    bool capture();

    // A changed passage is provisional until the engine accepts it exactly.
    struct Resume
    {
        bool valid = false;
        std::shared_ptr<HomeProgress> moved;
    };

    Resume checkResume(const QString &currentProfile);
    library::Store::RecentSource recentSource(const QString &directory, const QString &internal,
                                              const QString &card) const;
    ReadingProgress observed() const;
    bool save(int page, int pages, bool finished, const QString &position = {});

private:
    bool sameFile() const;
    QString database, book, profile;
    struct Source;
    std::shared_ptr<Source> file;
    QVariantList baseline;
};
} // namespace kobalt::pocketbook
