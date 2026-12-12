#pragma once

#include "platforms/kobo/common/dictionary_selection.h"
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

namespace pewter {
namespace dictionary {
struct Entry
{
    QString suffix, language;
    bool installed = true, custom = false;
};

struct Api
{
    QString requestedBook;
    int requestedType = 0, choices = 0;

    bool valid(const Entry *entry) const { return !entry->suffix.isEmpty(); }

    bool installed(const Entry *entry) const { return entry->installed; }

    bool custom(const Entry *entry) const { return entry->custom; }

    QString suffix(const Entry *entry) const { return entry->suffix; }

    QString path(const Entry *) const { return "/custom/fr.zip"; }

    QString language(const Entry *entry) const { return entry->language; }

    int device() const { return 1; }

    QString dbName(int) const { return "test"; }

    QString settings(const QString &book, int type, const QString &)
    {
        requestedBook = book;
        requestedType = type;
        return "-fr";
    }

    void select(QString *settings, const QVariant &id) { *settings = id.toString(); }

    Entry choose(const QString &volume, const QString &settings)
    {
        require(volume == requestedBook, "Nickel settings must belong to this volume");
        ++choices;
        return { settings, "fr" };
    }
};

// Only an indexed book can ask Nickel for content settings and an automatic dictionary.
inline void check()
{
    using namespace kobalt::nickel;
    QTemporaryDir root;
    require(root.isValid() && QDir(root.path()).mkpath(".adds/kobalt/books"),
            "Create an isolated Library");
    require(dictionaryBook("missing-volume", {}, true) == DictionaryBook::Missing,
            "An unknown cloud ID cannot use the local fallback");
    Api api;
    const QVector<Entry> entries{
        { "-de", "de", false }, { "-fr", "fr" }, { "-en", "en" }, { "-fr", "fr", true, true }
    };
    for (const auto *name : { "/Alice #1%20.epub", "/.adds/kobalt/books/Frankenstein.epub" }) {
        QFile file(root.path() + name);
        require(file.open(QIODevice::WriteOnly), "Create local book");
        file.close();
        const auto book = QStringLiteral("file://") + file.fileName();
        QVariantMap values;
        const auto kind = dictionaryBook(book, values, true);
        require(kind == DictionaryBook::Local, "An unindexed Library book is available");
        require(dictionaryBook(book, values, false) == DictionaryBook::Missing,
                "Nickel mode still requires a volume");
        std::unique_ptr<Entry> automatic;
        const auto lookup = [&](const QString &id, const QString &language) {
            return lookupDictionary(kind, book, book, values, id, language, entries, automatic,
                                    api);
        };
        require(lookup("", "en-GB") == &entries.at(2), "Match the EPUB language");
        require(lookup("", "") == &entries.at(1), "Keep catalogue order without a language");
        require(lookup("", "de") == &entries.at(1), "Skip unavailable dictionaries");
        require(lookup("-fr", "en") == &entries.at(1), "Use the selected standard dictionary");
        require(lookup("custom:/custom/fr.zip", "en") == &entries.at(3),
                "Use the selected custom dictionary");
        require(!lookup("-de", "en"), "A missing selection cannot redirect the lookup");
        require(api.requestedBook.isEmpty() && !api.choices, "No Nickel settings for local books");
        values.insert("ContentID", "another-volume");
        require(dictionaryBook(book, values, true) == DictionaryBook::Missing,
                "Reject a different volume");
        require(file.remove() && dictionaryBook(book, {}, true) == DictionaryBook::Missing,
                "A deleted book is no longer available");
    }
    const QString book = "indexed";
    QVariantMap values;
    values.insert("ContentID", book);
    values.insert("ContentType", 6);
    const auto kind = dictionaryBook(book, values, true);
    std::unique_ptr<Entry> automatic;
    require(kind == DictionaryBook::Indexed
                    && lookupDictionary(kind, book, book, values, "", "en", entries, automatic, api)
                            == &entries.at(1)
                    && api.requestedType == 6 && api.choices == 1,
            "An indexed book keeps Nickel's automatic dictionary");
    require(lookupDictionary(kind, book, book, values, "-en", "fr", entries, automatic, api)
                            == &entries.at(2)
                    && automatic->suffix == "-en",
            "A standard choice overrides only the retrieved settings");
    require(lookupDictionary(kind, book, book, values, "custom:/custom/fr.zip", "en", entries,
                             automatic, api)
                            == &entries.at(3)
                    && automatic->suffix == "-fr",
            "A custom path stays out of Nickel's suffix setting");
}
} // namespace dictionary
} // namespace pewter
