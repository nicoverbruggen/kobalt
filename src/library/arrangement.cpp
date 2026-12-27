#include "arrangement.h"
#include "support/qt_compat.h"
#include <algorithm>
#include <utility>

namespace kobalt::library {
namespace {
QString foldedKey(const QString &text, bool numeric)
{
    const auto decomposed = text.normalized(QString::NormalizationForm_KD);
    QString result;
    result.reserve(decomposed.size());
    for (int i = 0; i < decomposed.size(); ++i) {
        const auto character = decomposed.at(i);
        if (character.category() == QChar::Mark_NonSpacing)
            continue;
        // Decimal runs must also compare consistently against non-digits.
        // Keep the original script in search queries and matches.
        if (numeric && character.unicode() >= 0x80) {
            uint code = character.unicode();
            if (character.isHighSurrogate() && i + 1 < decomposed.size()
                && decomposed.at(i + 1).isLowSurrogate())
                code = QChar::surrogateToUcs4(character, decomposed.at(i + 1));
            if (QChar::isDigit(code)) {
                result.append(QChar('0' + QChar::digitValue(code)));
                if (character.isHighSurrogate())
                    ++i;
                continue;
            }
        }
        result.append(character.toCaseFolded());
    }
    return result;
}

// Compares without case or accents, and reads runs of digits as numbers so
// "Book 9" comes before "Book 10". QCollator would depend on whether Qt was
// built with ICU, which differs between hosts.
int naturalCompare(const QString &a, const QString &b)
{
    int i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i].isDigit() && b[j].isDigit()) {
            int endA = i, endB = j;
            while (endA < a.size() && a[endA].isDigit())
                ++endA;
            while (endB < b.size() && b[endB].isDigit())
                ++endB;
            while (i + 1 < endA && a[i] == '0')
                ++i;
            while (j + 1 < endB && b[j] == '0')
                ++j;
            if (endA - i != endB - j)
                return endA - i < endB - j ? -1 : 1;
            while (i < endA) {
                if (a[i] != b[j])
                    return a[i] < b[j] ? -1 : 1;
                ++i;
                ++j;
            }
            continue;
        }
        if (a[i] != b[j])
            return a[i] < b[j] ? -1 : 1;
        ++i;
        ++j;
    }
    return int(a.size() - i) - int(b.size() - j);
}

// "Mary Shelley" files under Shelley. A name already written "Shelley, Mary"
// files under its first part.
QString surnameKey(const QString &author)
{
    if (author.contains(','))
        return author;
    const auto parts = author.split(' ', qt::skipEmptyParts);
    return parts.isEmpty()
            ? QString()
            : parts.last() + ' ' + QStringList(parts.mid(0, parts.size() - 1)).join(' ');
}
} // namespace

QString searchKey(const QString &text)
{
    return foldedKey(text, false);
}

QString firstAuthor(const Book &book)
{
    // Several creators are stored joined by ", ". A single "Surname, Given"
    // creator cannot be told apart, so only the first comma part is used when
    // it contains a space.
    const auto first = book.author.section(QStringLiteral(", "), 0, 0).trimmed();
    return first.contains(' ') ? first : book.author.trimmed();
}

QVector<const Book *> arrange(const Index &index, const Query &query)
{
    QVector<const Book *> result;
    const auto needle = searchKey(query.text.trimmed());
    for (const auto &book : index.books) {
        if (book.hidden || (query.filter == Filter::Reading && book.status() != Status::Reading)
            || (query.filter == Filter::HideFinished && book.status() == Status::Finished))
            continue;
        if (!needle.isEmpty() && !searchKey(book.displayTitle()).contains(needle)
            && !searchKey(book.author).contains(needle) && !searchKey(book.series).contains(needle))
            continue;
        result.append(&book);
    }
    if (query.sort == Sort::Opened || query.sort == Sort::Added) {
        // Most dates differ. Only prepare titles to break ties.
        std::sort(result.begin(), result.end(), [&](const Book *a, const Book *b) {
            if (query.sort == Sort::Opened && a->opened != b->opened)
                return a->opened > b->opened;
            if (a->added != b->added)
                return a->added > b->added;
            const int compared = naturalCompare(foldedKey(a->displayTitle(), true),
                                                foldedKey(b->displayTitle(), true));
            return compared ? compared < 0 : a->key < b->key;
        });
        return result;
    }

    // Prepare each key once for this sort. A scan can change the metadata
    // before the next rebuild. A nonempty name can fold to an empty string.
    struct Entry
    {
        const Book *book;
        QString title;
        QString group;
        bool missing;
    };

    QVector<Entry> entries;
    entries.reserve(result.size());
    for (const auto *book : result) {
        Entry entry{ book, foldedKey(book->displayTitle(), true), {}, false };
        if (query.sort == Sort::Author) {
            const auto author = firstAuthor(*book);
            entry.missing = author.isEmpty();
            entry.group = foldedKey(surnameKey(author), true);
        } else if (query.sort == Sort::Series) {
            entry.missing = book->series.isEmpty();
            entry.group = foldedKey(book->series, true);
        }
        entries.append(std::move(entry));
    }
    std::sort(entries.begin(), entries.end(), [&](const Entry &a, const Entry &b) {
        if (query.sort != Sort::Title) {
            if (a.missing != b.missing)
                return b.missing;
            if (const int compared = naturalCompare(a.group, b.group))
                return compared < 0;
            if (query.sort == Sort::Series && a.book->seriesIndex != b.book->seriesIndex)
                return a.book->seriesIndex < b.book->seriesIndex;
        }
        const int compared = naturalCompare(a.title, b.title);
        return compared ? compared < 0 : a.book->key < b.book->key;
    });
    for (int i = 0; i < entries.size(); ++i)
        result[i] = entries[i].book;
    return result;
}
} // namespace kobalt::library
