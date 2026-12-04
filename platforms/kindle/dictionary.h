#pragma once
#include "platform/api/dictionary_service.h"
#include <memory>

namespace kobalt::kindle {
bool prepareDictionaries(const QString &source, const QString &cache);
std::unique_ptr<DictionaryService>
installedDictionaries(const QString &source, const QString &cache, const QByteArray &defaults);
} // namespace kobalt::kindle
