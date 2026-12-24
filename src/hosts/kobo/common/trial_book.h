#pragma once
#include <QSize>
#include <QString>
#include <functional>
#include <memory>

namespace kobalt {
class ReaderSession;
class SourceLease;

namespace native {
class PublicationEndpoint;
}

// A small built-in book. After an update Kobalt opens it in the background, as
// it would open a book of the reader, before it accepts the new version.
struct TrialBook
{
    QString path;
    std::shared_ptr<native::PublicationEndpoint> source;
};

// Writes the book to a folder and opens the copy, so this covers the storage
// too. The name has no .epub, so Nickel does not add it to My Books. Call it on
// a worker thread. The source is empty after a failure.
TrialBook prepareTrialBook(const QString &directory);
enum class TrialOpening { Opened, Failed, Interrupted };
// Lays out the book and draws its first page. Uses the default settings, so a
// setting or style sheet of the reader cannot fail the update.
void openTrialBook(ReaderSession &session, const TrialBook &book, QSize screen,
                   const std::shared_ptr<SourceLease> &lease,
                   std::function<void(TrialOpening)> done);
} // namespace kobalt
