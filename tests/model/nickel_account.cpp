#include "tests/pewter/database_formats.h"
#include "platforms/kobo/nickel-qt5/native_account.h"
#include "check.h"
#include <QCoreApplication>
#include <QTemporaryDir>

// Checks that an unavailable account read differs from a confirmed sign-out,
// and that the account cache keeps only a successful read.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    require(directory.isValid(), "Create account fixture");
    const auto path = directory.filePath("account.sqlite");
    auto reader = QSqlDatabase::addDatabase("QSQLITE", "account-reader");
    reader.setDatabaseName(path);
    require(reader.open(), "Open account reader");
    QSqlQuery query(reader);
    require(query.exec("PRAGMA busy_timeout=0")
                    && pewter::formats::createDatabase(reader, pewter::formats::nativeFormat())
                    && query.exec("INSERT INTO user (UserID, UserKey) VALUES ('original', '')"),
            "Create account fixture row");
    auto account = kobalt::nickel_qt5::readAccount(reader);
    require(account.valid && account.identity == "original", "Read initial account");
    auto writer = QSqlDatabase::addDatabase("QSQLITE", "account-writer");
    writer.setDatabaseName(path);
    require(writer.open(), "Open competing account writer");
    QSqlQuery lock(writer);
    require(lock.exec("BEGIN EXCLUSIVE"), "Hold exclusive account transaction");
    account = kobalt::nickel_qt5::readAccount(reader);
    require(!account.valid
                    && kobalt::nickel_qt5::checkAccount(account, "original")
                            == kobalt::nickel_qt5::AccountCheck::Deferred,
            "A busy account read was reported as a confirmed sign-out");
    kobalt::nickel_qt5::AccountCache cache;
    int reads = 0;
    const auto cached = [&] {
        return cache.get([&] {
            ++reads;
            return kobalt::nickel_qt5::readAccount(reader);
        });
    };
    require(!cached().valid && !cached().valid && reads == 2, "A busy account read was cached");
    require(lock.exec("ROLLBACK"), "Release account transaction");
    account = kobalt::nickel_qt5::readAccount(reader);
    require(account.valid && account.identity == "original"
                    && kobalt::nickel_qt5::checkAccount(account, "original")
                            == kobalt::nickel_qt5::AccountCheck::Current,
            "Account read did not recover");
    account = cached();
    require(account.valid && account.identity == "original" && reads == 3,
            "Account cache did not read after a busy read");
    require(query.exec("UPDATE user SET UserID='replacement'"), "Replace account");
    account = cached();
    require(account.valid && account.identity == "original" && reads == 3,
            "A second cached check read the database again");
    cache.forget();
    account = cached();
    require(account.valid && account.identity == "replacement" && reads == 4,
            "A forgotten account was not read again");
    account = kobalt::nickel_qt5::readAccount(reader);
    require(account.valid && account.identity == "replacement"
                    && kobalt::nickel_qt5::checkAccount(account, "original")
                            == kobalt::nickel_qt5::AccountCheck::Changed,
            "Changed account was concealed");
    require(query.exec("DELETE FROM user"), "Sign out fixture account");
    account = kobalt::nickel_qt5::readAccount(reader);
    require(account.valid && account.identity.isEmpty()
                    && kobalt::nickel_qt5::checkAccount(account, "original")
                            == kobalt::nickel_qt5::AccountCheck::Changed,
            "Confirmed sign-out was deferred");
    require(query.exec("DROP TABLE user"), "Remove unavailable account table");
    require(!kobalt::nickel_qt5::readAccount(reader).valid,
            "A failed account query was reported as a confirmed sign-out");
}
