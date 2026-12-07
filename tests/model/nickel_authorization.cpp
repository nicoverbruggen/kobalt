#include "platforms/kobo/common/native_authorization.h"
#include "platforms/kobo/common/publication_source.h"
#include "platforms/kobo/nickel-qt5/native_types.h"
#include "tests/pewter/database_formats.h"
#include "check.h"
#include <QCoreApplication>
#include <QMetaType>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <thread>
#include <vector>

// Fake firmware 4 Nickel. The classes and functions have the names that the
// Qt 5 adapter resolves with dlsym, so the adapter finds them in this program.
namespace {
struct Book
{
    QString id;
    bool present = true, cancelled = false, borrowed = false, loanOpens = true;
};

Book book;
int volumeReads = 0, warnings = 0, exitedBooks = 0, removedVolumes = 0, signOuts = 0;
} // namespace

class Content
{
public:
    QString getId() const;
};

// Like Nickel's Volume on firmware 4, a handle of two words.
class Volume : public Content
{
public:
    explicit Volume(const Book *book = nullptr) : book(book) { }

    Volume(const Volume &) = delete;
    Volume &operator=(const Volume &) = delete;
    ~Volume();
    bool isBorrowed() const;
    const Book *book;
    void *unused = nullptr;
};

static_assert(sizeof(Volume) == sizeof(kobalt::Volume));

Volume::~Volume() = default;

QString Content::getId() const
{
    const auto *volume = static_cast<const Volume *>(this);
    return volume->book ? volume->book->id : QString();
}

bool Volume::isBorrowed() const
{
    return book && book->borrowed;
}

class Device
{
public:
    static Device *getCurrentDevice();
    const QString &getDbName() const;
};

Device *Device::getCurrentDevice()
{
    static Device device;
    return &device;
}

const QString &Device::getDbName() const
{
    static const QString name = "nickel";
    return name;
}

class DatabaseAdapter
{
public:
    static QSqlDatabase dbConnection(QString name, bool create);
};

QSqlDatabase DatabaseAdapter::dbConnection(QString name, bool)
{
    return QSqlDatabase::database(name, false);
}

class VolumeManager : public QObject
{
    Q_OBJECT
public:
    static VolumeManager *sharedInstance();
    static Volume getById(const QString &id, const QString &database);
signals:
    void volumeChanged(const Volume &volume);
};

VolumeManager *VolumeManager::sharedInstance()
{
    static VolumeManager manager;
    return &manager;
}

Volume VolumeManager::getById(const QString &id, const QString &)
{
    ++volumeReads;
    return Volume(book.present && id == book.id ? &book : nullptr);
}

class N3SyncManager : public QObject
{
    Q_OBJECT
public:
    static N3SyncManager *sharedInstance();
signals:
    void finished();
    void userProfileUpdated();
};

N3SyncManager *N3SyncManager::sharedInstance()
{
    static N3SyncManager manager;
    return &manager;
}

class SubscriptionWorkflowManager
{
public:
    static QString getSyncWarning(const Volume &volume);
};

// Nickel decides here whether a subscription book must close and calls its
// maybeExitBook, which Kobalt hooks.
QString SubscriptionWorkflowManager::getSyncWarning(const Volume &volume)
{
    ++warnings;
    if (volume.book && volume.book->cancelled)
        kobalt::kobalt_authorization_exit_book(nullptr, &volume);
    return {};
}

class OverDriveWorkflowManager
{
public:
    static bool openBook(const Volume &volume);
};

bool OverDriveWorkflowManager::openBook(const Volume &volume)
{
    return volume.book && volume.book->loanOpens;
}

namespace kobalt::native {
const PublicationSource &publicationSource()
{
    static const PublicationSource source{ [] { return true; }, nullptr };
    return source;
}
} // namespace kobalt::native

namespace {
using kobalt::NativeAuthorization;
using Reason = NativeAuthorization::Reason;

std::vector<Reason> revocations;

void processEvents()
{
    QCoreApplication::processEvents();
}

// Starts a session on a book that Nickel still allows.
void open(NativeAuthorization &authorization)
{
    book = Book{ "book-1" };
    revocations.clear();
    require(authorization.begin(book.id), "A session on an allowed book did not begin");
    require(!authorization.invalidated(), "A new session started invalidated");
}

void requireRevoked(const NativeAuthorization &authorization, Reason reason, const char *message)
{
    require(revocations.size() == 1 && revocations.front() == reason && authorization.invalidated(),
            message);
}

void requireOpen(const NativeAuthorization &authorization, const char *message)
{
    require(revocations.empty() && !authorization.invalidated(), message);
}

void checks(NativeAuthorization &authorization)
{
    open(authorization);
    warnings = volumeReads = 0;
    require(authorization.checkNow() && warnings == 1 && volumeReads == 1,
            "A fresh check did not allow the book through Nickel's checks");
    requireOpen(authorization, "A fresh check revoked the book");

    emit N3SyncManager::sharedInstance() -> finished();
    emit N3SyncManager::sharedInstance() -> userProfileUpdated();
    processEvents();
    require(warnings == 2, "Two sync signals did not run one requested check");
    requireOpen(authorization, "A requested check revoked an allowed book");

    // Each of Nickel's decisions revokes the open book once.
    open(authorization);
    book.cancelled = true;
    exitedBooks = 0;
    require(!authorization.checkNow(), "A cancelled subscription was allowed");
    requireRevoked(authorization, Reason::Subscription,
                   "A cancelled subscription did not revoke the book");
    require(exitedBooks == 1, "Nickel's maybeExitBook was not called after Kobalt's hook");
    require(!authorization.checkNow() && revocations.size() == 1,
            "A revoked book was checked again");

    open(authorization);
    book.present = false;
    require(!authorization.checkNow(), "A removed book was allowed");
    requireRevoked(authorization, Reason::Removed, "A removed book was not revoked");

    open(authorization);
    book.borrowed = true;
    book.loanOpens = false;
    require(!authorization.checkNow(), "A denied loan was allowed");
    requireRevoked(authorization, Reason::Borrowed, "A denied loan did not revoke the book");

    open(authorization);
    book.borrowed = true;
    require(authorization.checkNow(), "A loan that opens was refused");
    requireOpen(authorization, "A loan that opens revoked the book");

    open(authorization);
    signOuts = 0;
    kobalt::kobalt_authorization_sign_out(nullptr);
    requireRevoked(authorization, Reason::Account, "A sign-out did not revoke the book");
    require(signOuts == 1, "Nickel's sign-out was not called after Kobalt's hook");

    open(authorization);
    removedVolumes = 0;
    {
        const Volume volume(&book);
        kobalt::kobalt_authorization_volume_removed(nullptr, &volume);
        kobalt::kobalt_authorization_volume_removed(nullptr, &volume);
    }
    requireRevoked(authorization, Reason::Removed,
                   "A removed volume did not revoke the book exactly once");
    require(removedVolumes == 2, "Nickel's volume removal was not called after Kobalt's hook");

    // Simulated decisions for this session revoke it once.
    for (const auto reason :
         { Reason::Subscription, Reason::Removed, Reason::Account, Reason::Borrowed }) {
        open(authorization);
        NativeAuthorization::testNotify(reason, book.id, authorization.generation());
        NativeAuthorization::testNotify(reason, book.id, authorization.generation());
        requireRevoked(authorization, reason, "A simulated decision did not revoke the book once");
    }

    // Decisions for another book or another session leave the book open.
    open(authorization);
    for (const auto reason : { Reason::Subscription, Reason::Removed, Reason::Borrowed })
        NativeAuthorization::testNotify(reason, "book-2", authorization.generation());
    requireOpen(authorization, "A decision for another book revoked the open book");
    for (const auto reason :
         { Reason::Subscription, Reason::Removed, Reason::Account, Reason::Borrowed }) {
        NativeAuthorization::testNotify(reason, book.id, authorization.generation() - 1);
        NativeAuthorization::testNotify(reason, book.id, authorization.generation() + 1);
    }
    requireOpen(authorization, "A decision for another session revoked the book");
    {
        const Book other{ "book-2" };
        const Volume volume(&other);
        kobalt::kobalt_authorization_exit_book(nullptr, &volume);
        kobalt::kobalt_authorization_volume_removed(nullptr, &volume);
    }
    requireOpen(authorization, "Nickel's decision for another book revoked the open book");
    require(authorization.checkNow(), "The open book was refused after unrelated decisions");

    // An event raised during one session reaches the interface thread after
    // the next session began.
    open(authorization);
    std::thread worker(
            [] { NativeAuthorization::notify(Reason::Removed, QStringLiteral("book-1")); });
    worker.join();
    authorization.end();
    require(authorization.begin(book.id), "The next session did not begin");
    processEvents();
    requireOpen(authorization, "An event of a closed session revoked the next session");

    // Events after end() are ignored.
    const auto ended = authorization.generation();
    authorization.end();
    for (const auto reason :
         { Reason::Subscription, Reason::Removed, Reason::Account, Reason::Borrowed }) {
        NativeAuthorization::testNotify(reason, book.id, ended);
        NativeAuthorization::notify(reason, book.id);
    }
    {
        const Volume volume(&book);
        kobalt::kobalt_authorization_exit_book(nullptr, &volume);
        kobalt::kobalt_authorization_volume_removed(nullptr, &volume);
    }
    kobalt::kobalt_authorization_sign_out(nullptr);
    processEvents();
    require(revocations.empty() && !authorization.invalidated() && !authorization.checkNow(),
            "An event after end() reached the closed session");

    // A denied or unavailable next check, called directly or requested by Nickel.
    open(authorization);
    authorization.testNextCheck = NativeAuthorization::TestCheck::Deny;
    require(!authorization.checkNow(), "A denied check allowed the book");
    requireRevoked(authorization, Reason::Borrowed, "A denied check did not revoke the book");

    open(authorization);
    authorization.testNextCheck = NativeAuthorization::TestCheck::Deny;
    emit N3SyncManager::sharedInstance() -> finished();
    processEvents();
    requireRevoked(authorization, Reason::Borrowed,
                   "A denied requested check did not revoke the book");

    open(authorization);
    warnings = 0;
    authorization.testNextCheck = NativeAuthorization::TestCheck::Unavailable;
    require(!authorization.checkNow() && warnings == 0, "An unavailable check reached Nickel");
    requireOpen(authorization, "An unavailable check revoked the book");
    require(authorization.checkNow() && warnings == 1,
            "The check after an unavailable check did not reach Nickel");

    open(authorization);
    warnings = 0;
    authorization.testNextCheck = NativeAuthorization::TestCheck::Unavailable;
    {
        const Volume volume(&book);
        emit VolumeManager::sharedInstance() -> volumeChanged(volume);
    }
    processEvents();
    require(warnings == 0, "An unavailable requested check reached Nickel");
    requireOpen(authorization, "An unavailable requested check revoked the book");
    emit N3SyncManager::sharedInstance() -> finished();
    processEvents();
    require(warnings == 1, "The requested check after an unavailable check did not run");
    requireOpen(authorization, "The requested check after an unavailable check revoked the book");

    // A blocked session defers a requested check until it is unblocked.
    open(authorization);
    warnings = 0;
    authorization.setBlocked(true);
    require(!authorization.checkNow(), "A blocked session ran a check");
    emit N3SyncManager::sharedInstance() -> finished();
    processEvents();
    require(warnings == 0, "A blocked session ran a requested check");
    authorization.setBlocked(false);
    processEvents();
    require(warnings == 1, "Unblocking did not run the deferred check");
    requireOpen(authorization, "The deferred check revoked the book");

    // A closed Nickel database defers the check and refuses a new session.
    open(authorization);
    auto nickel = QSqlDatabase::database("nickel", false);
    nickel.close();
    require(!authorization.checkNow(), "A check ran with Nickel's database closed");
    requireOpen(authorization, "A closed database revoked the book");
    require(!authorization.begin(book.id), "A session began with Nickel's database closed");
    require(nickel.open(), "Reopen Nickel's database");
    authorization.end();
}

// An exclusive lock makes every account read fail, so a check that succeeds
// under it did not read the database.
void accountCache(NativeAuthorization &authorization, QSqlQuery &lock)
{
    open(authorization);
    require(lock.exec("BEGIN EXCLUSIVE"), "Lock Nickel's database");
    require(authorization.checkNow() && authorization.checkNow(),
            "A check read the account again after a successful read");
    authorization.end();
    require(authorization.begin(book.id), "A new session read the account again");

    NativeAuthorization::testNotify(Reason::Account, book.id, authorization.generation());
    requireRevoked(authorization, Reason::Account, "A simulated account change did not revoke");
    require(!authorization.begin(book.id), "A reported account change kept the cached account");
    require(lock.exec("ROLLBACK"), "Unlock Nickel's database");
    open(authorization);

    // A stale account event leaves the book open, but the next check still
    // reads the account and finds the change.
    NativeAuthorization::testNotify(Reason::Account, book.id, authorization.generation() - 1);
    requireOpen(authorization, "A stale account event revoked the book");
    require(lock.exec("UPDATE user SET UserID='replacement'"), "Replace Nickel's account");
    require(!authorization.checkNow(), "A changed account was allowed");
    requireRevoked(authorization, Reason::Account, "A changed account did not revoke the book");
    require(lock.exec("UPDATE user SET UserID='original'"), "Restore Nickel's account");

    // A sign-out with no book open still discards the cached account.
    open(authorization);
    authorization.end();
    kobalt::kobalt_authorization_sign_out(nullptr);
    require(lock.exec("BEGIN EXCLUSIVE"), "Lock Nickel's database again");
    require(!authorization.begin(book.id), "A sign-out kept the cached account");
    require(lock.exec("ROLLBACK"), "Unlock Nickel's database again");
    open(authorization);
    authorization.end();
}
} // namespace

// Checks NativeAuthorization's firmware 4 adapter against a fake Nickel:
// checks, native and simulated revocations, stale and closed sessions,
// denied, unavailable and blocked checks, and the cached account.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    qRegisterMetaType<Volume>("Volume");
    kobalt::nativeMaybeExitBook = [](void *, const void *) { ++exitedBooks; };
    kobalt::nativeVolumeRemoved = [](void *, const void *) { ++removedVolumes; };
    kobalt::nativeAccountSignOut = [](void *) { ++signOuts; };

    QTemporaryDir directory;
    require(directory.isValid(), "Create Nickel fixture");
    auto nickel = QSqlDatabase::addDatabase("QSQLITE", "nickel");
    nickel.setDatabaseName(directory.filePath("KoboReader.sqlite"));
    require(nickel.open(), "Open Nickel's database");
    QSqlQuery query(nickel);
    require(pewter::formats::createDatabase(nickel, pewter::formats::nativeFormat())
                    && query.exec("INSERT INTO user (UserID, UserKey) VALUES ('original', '')"),
            "Create Nickel's account");

    NativeAuthorization authorization;
    require(authorization.available(), "The adapter did not accept the fake Nickel");
    authorization.revoked = [](Reason reason) { revocations.push_back(reason); };
    checks(authorization);

    auto writer = QSqlDatabase::addDatabase("QSQLITE", "nickel-writer");
    writer.setDatabaseName(nickel.databaseName());
    require(writer.open(), "Open a second Nickel connection");
    QSqlQuery lock(writer);
    require(lock.exec("PRAGMA busy_timeout=0"), "Disable the writer's busy wait");
    accountCache(authorization, lock);
}

#include "nickel_authorization.moc"
