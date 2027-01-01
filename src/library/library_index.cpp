#include "library_index.h"
#include "publication/metadata_direction.h"
#include "support/qt_compat.h"
#include "book_metadata.h"
#include <QJsonArray>
#include <QSet>
#include <algorithm>
#include <limits>

namespace kobalt::library {
namespace {
const char *const views[] = { "list", "grid", "home" };
const char *const sorts[] = { "opened", "added", "title", "author", "series" };
const char *const marks[] = { "", "finished", "unread" };
const char *const coverSizes[] = { "small", "medium", "large" };

template <typename T, size_t N>
T named(const QString &name, const char *const (&names)[N], T fallback)
{
    for (size_t i = 0; i < N; ++i)
        if (name == QLatin1String(names[i]))
            return T(i);
    return fallback;
}
} // namespace

bool Book::needsMetadata() const
{
    // Version 2 cached over-limit Markdown as unreadable. Leave unrelated
    // books alone so an upgrade does not reread the entire shelf.
    if (metadataVersion == 3 && metadata == 2)
        return hidden
                && (name.endsWith(".md", Qt::CaseInsensitive)
                    || name.endsWith(".markdown", Qt::CaseInsensitive));
    return metadata < metadataVersion;
}

QString Book::displayTitle() const
{
    if (!title.isEmpty())
        return title;
    const int split = bookExtensionStart(name);
    return split < 0 ? name : name.left(split);
}

QString Book::titleText() const
{
    return directedMetadata(displayTitle(), information.value("titleDirection").toString());
}

QString Book::authorText() const
{
    return information.value("authorText").toString(author);
}

Status Book::status() const
{
    if (mark == Mark::Unread)
        return Status::New;
    if (mark == Mark::Finished || (mark == Mark::None && finished))
        return Status::Finished;
    return opened > 0 ? Status::Reading : Status::New;
}

const char *Book::storedMark() const
{
    return marks[int(mark)];
}

qint64 Book::storedInteger(double value)
{
    // Both JSON and SQLite can supply a real number outside the signed range.
    // The upper bound is exclusive: double rounds INT64_MAX up to 2^63.
    constexpr double lower = double(std::numeric_limits<qint64>::min());
    return value >= lower && value < -lower ? qint64(value) : 0;
}

Book Book::fromJson(const QJsonObject &value)
{
    Book book;
    book.key = value.value("key").toString();
    book.folder = value.value("folder").toString();
    book.name = value.value("name").toString();
    book.title = value.value("title").toString();
    book.author = value.value("author").toString();
    book.cover = value.value("cover").toString();
    book.series = value.value("series").toString();
    book.seriesIndex = value.value("series_index").toDouble();
    book.metadata = value.value("metadata").toInt();
    book.size = storedInteger(value.value("size").toDouble());
    book.modified = storedInteger(value.value("modified").toDouble());
    book.added = storedInteger(value.value("added").toDouble());
    book.opened = storedInteger(value.value("opened").toDouble());
    book.percent = value.value("percent").toInt();
    book.finished = value.value("finished").toBool();
    book.hidden = value.value("hidden").toBool();
    book.normalizeStoredFields(value.value("mark").toString());
    return book;
}

void Book::normalizeStoredFields(const QString &storedMark)
{
    mark = named(storedMark, marks, Mark::None);
    percent = qBound(0, percent, 100);
    seriesIndex = qMax(0.0, seriesIndex);
    // A cover is a file name in the cover folder, never a path.
    if (cover.contains('/') || cover.contains('\\') || cover.startsWith('.'))
        cover.clear();
}

Settings Settings::fromJson(const QJsonObject &options)
{
    Settings result;
    result.view = named(options.value("view").toString(), views, result.view);
    result.sort = named(options.value("sort").toString(), sorts, result.sort);
    result.hideFinished = options.value("hide_finished").toBool(result.hideFinished);
    result.coverSize = named(options.value("cover_size").toString(), coverSizes, result.coverSize);
    result.checkAtStart = options.value("check_at_start").toBool(result.checkAtStart);
    const auto opened = options.value("dismissed_native_openings").toObject();
    for (const auto &key : options.value("dismissed_recent").toArray())
        if (!key.toString().isEmpty())
            result.dismissedRecent.insert(key.toString(),
                                          opened.value(key.toString()).toString().toLongLong());
    return result;
}

QJsonObject Settings::json() const
{
    QJsonObject opened;
    for (auto it = dismissedRecent.cbegin(); it != dismissedRecent.cend(); ++it)
        if (it.value() > 0)
            opened.insert(it.key(), QString::number(it.value()));
    return qt::object({ { "dismissed_recent", QJsonArray::fromStringList(dismissedRecent.keys()) },
                        { "dismissed_native_openings", opened },
                        { "view", QLatin1String(views[int(view)]) },
                        { "sort", QLatin1String(sorts[int(sort)]) },
                        { "hide_finished", hideFinished },
                        { "cover_size", QLatin1String(coverSizes[int(coverSize)]) },
                        { "check_at_start", checkAtStart } });
}

bool Index::restore(const QJsonObject &root)
{
    if (root.value("schema") != QJsonValue(1) || !root.value("folders").isArray()
        || !root.value("books").isArray())
        return false;
    folders.clear();
    books.clear();
    for (const auto &item : root.value("folders").toArray()) {
        const auto object = item.toObject();
        const Folder folder{ object.value("key").toString(), object.value("label").toString() };
        if (!item.isObject() || folder.key.isEmpty() || hasFolder(folder.key))
            return false;
        folders.append(folder);
    }
    for (const auto &item : root.value("books").toArray()) {
        auto book = Book::fromJson(item.toObject());
        if (!item.isObject() || book.key.isEmpty() || books.contains(book.key)
            || (!book.folder.isEmpty() && !hasFolder(book.folder)))
            return false;
        books.insert(book.key, book);
    }
    settings = Settings::fromJson(root.value("settings").toObject());
    return true;
}

bool Index::hasFolder(const QString &key) const
{
    for (const auto &folder : folders)
        if (folder.key == key)
            return true;
    return false;
}

bool Index::addFolder(const Folder &folder)
{
    for (auto &existing : folders)
        if (existing.key == folder.key) {
            existing.label = folder.label;
            return false;
        }
    folders.append(folder);
    return true;
}

QStringList Index::removeFolder(const QString &key, QStringList *changedBooks)
{
    QStringList covers;
    for (int i = folders.size() - 1; i >= 0; --i)
        if (folders[i].key == key)
            folders.removeAt(i);
    for (auto it = books.begin(); it != books.end();) {
        if (it->folder == key) {
            if (changedBooks)
                changedBooks->append(it.key());
            // A book belongs to one folder. Another folder that contains it
            // takes it over with its cover, mark and opening time.
            const auto other =
                    std::find_if(folders.cbegin(), folders.cend(), [&](const Folder &folder) {
                        // LocalSource skips dot folders below a selected root.
                        // The selected root itself may be hidden.
                        const auto prefix =
                                folder.key.endsWith('/') ? folder.key : folder.key + '/';
                        return it.key().startsWith(prefix)
                                && it.key().indexOf(QStringLiteral("/."), prefix.size() - 1) < 0;
                    });
            if (other != folders.cend()) {
                it->folder = other->key;
                ++it;
                continue;
            }
            if (!it->cover.isEmpty())
                covers.append(it->cover);
            it = books.erase(it);
        } else
            ++it;
    }
    return covers;
}

QString Index::removeBook(const QString &key)
{
    const auto cover = books.value(key).cover;
    books.remove(key);
    return cover;
}

const Book *Index::recentBook(const QString &key) const
{
    const auto &entries = recentOnly.contains(key) ? recentOnly : books;
    const auto it = entries.constFind(key);
    return it != entries.cend() && isRecent(*it) ? &it.value() : nullptr;
}

namespace {
constexpr qint64 maxDismissedBytes = 6144;
}

void Index::dismissRecent(const QString &key, qint64 opened)
{
    auto &dismissed = settings.dismissedRecent;
    dismissed.insert(key, opened);
    // The list shares the settings file, which has a size limit. A native book
    // is listed twice there, with its opening time.
    const auto cost = [](const QString &name, qint64 time) {
        return (time > 0 ? 2 : 1) * (name.toUtf8().size() + 16);
    };
    qint64 size = 0;
    for (auto it = dismissed.cbegin(); it != dismissed.cend(); ++it)
        size += cost(it.key(), it.value());
    // Forget books that left the Library first, then the least recently opened.
    while (size > maxDismissedBytes && dismissed.size() > 1) {
        QString oldest;
        qint64 oldestOpened = 0;
        for (auto it = dismissed.cbegin(); it != dismissed.cend(); ++it) {
            if (it.key() == key)
                continue;
            const auto lastOpened = qMax(it.value(), books.value(it.key()).opened);
            if (oldest.isEmpty() || lastOpened < oldestOpened) {
                oldest = it.key();
                oldestOpened = lastOpened;
            }
        }
        size -= cost(oldest, dismissed.take(oldest));
    }
}

bool Index::isRecent(const Book &book) const
{
    return !book.hidden && !book.key.isEmpty() && !settings.dismissedRecent.contains(book.key)
            && book.opened > 0 && book.mark != Book::Mark::Unread
            && (!settings.hideFinished || book.status() != Status::Finished);
}

QVector<const Book *> Index::recentBooks(const QString &currentKey, int capacity,
                                         const std::function<bool(const Book &)> &available) const
{
    // Rank the in-memory entries once. Probe files newest first and stop as
    // soon as the row is full, even on a shelf with thousands of books.
    QVector<const Book *> candidates;
    for (const auto &book : books)
        if (book.key != currentKey && isRecent(book))
            candidates.append(&book);
    for (const auto &book : recentOnly)
        if (book.key != currentKey && isRecent(book))
            candidates.append(&book);
    const auto older = [](const Book *a, const Book *b) {
        return a->opened == b->opened ? a->key > b->key : a->opened < b->opened;
    };
    std::make_heap(candidates.begin(), candidates.end(), older);
    QVector<const Book *> recent;
    while (!candidates.isEmpty() && recent.size() < capacity) {
        std::pop_heap(candidates.begin(), candidates.end(), older);
        const auto *book = candidates.takeLast();
        if (available(*book))
            recent.append(book);
    }
    return recent;
}

int Index::visibleCount() const
{
    int count = 0;
    for (const auto &book : books)
        count += !book.hidden;
    return count;
}

Index::Plan Index::plan(const QString &folder, const QVector<Entry> &files,
                        const QString &subtree) const
{
    Plan result;
    QSet<QString> present;
    for (const auto &file : files) {
        present.insert(file.key);
        const auto known = books.constFind(file.key);
        if (known == books.constEnd() || known->size != file.size
            || known->modified != file.modified || known->needsMetadata()
            || (!known->folder.isEmpty() && known->name != file.name))
            result.read.append(file);
    }
    for (const auto &book : books)
        if (book.folder == folder && (subtree.isEmpty() || book.key.startsWith(subtree + '/'))
            && !present.contains(book.key))
            result.removed.append(book.key);
    return result;
}
} // namespace kobalt::library
