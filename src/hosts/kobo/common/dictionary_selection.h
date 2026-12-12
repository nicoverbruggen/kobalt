#pragma once

#include "dictionaries/manager.h"
#include "library/scanner.h"
#include "local_book_path.h"
#include <QFileInfo>
#include <QVariantMap>
#include <memory>

namespace kobalt::nickel {
// Preserve saved standard suffixes. Custom entries need their path as identity
// because Nickel can assign the same suffix to standard and custom dictionaries.
template <class Dictionary, class Api>
QString dictionaryId(const Dictionary &dictionary, const Api &api)
{
    return api.custom(&dictionary) ? QStringLiteral("custom:") + api.path(&dictionary)
                                   : api.suffix(&dictionary);
}

template <class Dictionaries, class Api>
QVector<DictionaryChoice> dictionaryChoices(const Dictionaries &dictionaries, const Api &api)
{
    QVector<DictionaryChoice> result;
    for (const auto &dictionary : dictionaries) {
        if (!api.valid(&dictionary) || !api.installed(&dictionary)) {
            continue;
        }
        const auto id = dictionaryId(dictionary, api);
        bool duplicate = false;
        for (const auto &choice : result) {
            duplicate |= choice.id == id;
        }
        if (!duplicate) {
            result.append({ id, api.name(&dictionary), api.language(&dictionary), true });
        }
    }
    return result;
}

// The returned pointer belongs to dictionaries; keep that list alive during lookup.
template <class Dictionaries, class Api>
const typename Dictionaries::value_type *installedDictionary(const Dictionaries &dictionaries,
                                                             const QString &id, const Api &api)
{
    for (const auto &dictionary : dictionaries) {
        if (api.valid(&dictionary) && api.installed(&dictionary)
            && dictionaryId(dictionary, api) == id) {
            return &dictionary;
        }
    }
    // Automatic and legacy selections contain only a suffix. A custom entry
    // can supply it when the standard dictionary is not installed.
    if (!id.startsWith("custom:")) {
        for (const auto &dictionary : dictionaries) {
            if (api.valid(&dictionary) && api.installed(&dictionary)
                && api.suffix(&dictionary) == id) {
                return &dictionary;
            }
        }
    }
    return nullptr;
}

enum class DictionaryBook { Indexed, Local, Missing };

inline DictionaryBook dictionaryBook(const QString &book, const QVariantMap &values,
                                     bool standalone)
{
    const auto id = values.value("ContentID").toString();
    if (!id.isEmpty())
        return id == book ? DictionaryBook::Indexed : DictionaryBook::Missing;
    if (standalone) {
        const QFileInfo file(localReaderBookPath(book));
        if (library::isBookName(file.fileName()) && file.isFile() && file.isReadable())
            return DictionaryBook::Local;
    }
    return DictionaryBook::Missing;
}

// An unindexed EPUB has no Nickel settings. Use its language only when the
// reader has no explicit choice. Keep Nickel's order among equal matches.
template <class Dictionaries, class Api>
const typename Dictionaries::value_type *localDictionary(const Dictionaries &dictionaries,
                                                         const QString &id, const QString &language,
                                                         const Api &api)
{
    if (!id.isEmpty())
        return installedDictionary(dictionaries, id, api);
    const auto code = DictionaryManager::normalizeLanguage(language);
    const typename Dictionaries::value_type *first = nullptr;
    for (const auto &dictionary : dictionaries) {
        if (!api.valid(&dictionary) || !api.installed(&dictionary))
            continue;
        if (!first)
            first = &dictionary;
        if (code.isEmpty()
            || DictionaryManager::normalizeLanguage(api.language(&dictionary)) == code)
            return &dictionary;
    }
    return first;
}

// The provider borrows either a catalogue entry or Nickel's automatic choice.
// Keep both alive until the synchronous lookup finishes.
template <class Dictionaries, class Dictionary, class Volume, class Api>
const Dictionary *lookupDictionary(DictionaryBook kind, const QString &book, const Volume &volume,
                                   const QVariantMap &values, QString id, const QString &language,
                                   const Dictionaries &dictionaries,
                                   std::unique_ptr<Dictionary> &automatic, Api &api)
{
    if (kind == DictionaryBook::Local)
        return localDictionary(dictionaries, id, language, api);
    if (kind != DictionaryBook::Indexed)
        return nullptr;
    auto settings =
            api.settings(book, values.value("ContentType").toInt(), api.dbName(api.device()));
    if (!id.isEmpty() && !id.startsWith("custom:"))
        api.select(&settings, QVariant(id));
    automatic.reset(new Dictionary(api.choose(volume, settings)));
    if (id.isEmpty() && api.valid(automatic.get()))
        id = api.suffix(automatic.get());
    const auto *installed = installedDictionary(dictionaries, id, api);
    return installed ? installed : automatic.get();
}
} // namespace kobalt::nickel
