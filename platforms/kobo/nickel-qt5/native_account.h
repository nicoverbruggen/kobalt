#pragma once
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QString>
#include <QVariant>
#include <atomic>

namespace kobalt::nickel_qt5 {
// An empty identity confirms sign-out only when the query succeeded.
struct AccountRead
{
    QString identity;
    bool valid = false;
};

inline AccountRead readAccount(QSqlDatabase database)
{
    QSqlQuery query(database);
    AccountRead result;
    if (!query.exec("SELECT UserID FROM user"))
        return result;
    if (query.next())
        result.identity = query.value(0).toString();
    result.valid = !query.lastError().isValid();
    return result;
}
enum class AccountCheck { Deferred, Current, Changed };

inline AccountCheck checkAccount(const AccountRead &read, const QString &known)
{
    if (!read.valid)
        return AccountCheck::Deferred;
    return read.identity == known ? AccountCheck::Current : AccountCheck::Changed;
}

// Keeps the signed-in account for the rest of the Nickel process, so that later
// checks skip the database. A device has one account, and only a sign-out
// changes it. Only a successful read is kept: a busy or failed read is tried
// again at the next check. forget() can run on any thread; the next get() on
// the interface thread then reads the database again.
class AccountCache
{
public:
    template <typename Read>
    AccountRead get(Read read)
    {
        if (forgotten_.exchange(false))
            known_ = false;
        if (known_)
            return { identity_, true };
        const AccountRead result = read();
        if (result.valid) {
            identity_ = result.identity;
            known_ = true;
        }
        return result;
    }

    void forget() { forgotten_.store(true); }

private:
    QString identity_;
    bool known_ = false;
    std::atomic_bool forgotten_{ false };
};
} // namespace kobalt::nickel_qt5
