#pragma once
#include "platform/api/dictionary_service.h"
#include <memory>
#include <functional>
#include <QHash>
#include <QThread>
#include <atomic>

namespace kobalt {
// File-backed indexes and dictzip chunks keep large dictionaries off the heap.
class StarDict
{
public:
    StarDict();
    ~StarDict();
    bool open(const QString &directory, const QString &id, QString *error);
    DictionaryResult lookup(const QString &word);
    static bool prepare(const QString &directory, const QString &id, QString *error,
                        const std::function<bool()> &cancelled = {},
                        const std::function<void(qint64, qint64)> &progress = {});

private:
    struct Data;
    std::unique_ptr<Data> data;
};

// One scan per storage mount. Only the GUI thread sees the published choices.
class FolderDictionaryScan final : public QThread
{
    Q_OBJECT
public:
    explicit FolderDictionaryScan(QString directory);
    ~FolderDictionaryScan() override;
    void startOnce();
    void cancel();

signals:
    void choicesChanged();

private:
    friend class FolderDictionaries;
    void run() override;
    const QString directory;
    QVector<DictionaryChoice> entries;
    std::atomic<unsigned> generation{ 0 };
    unsigned request = 0;
    bool started = false;
};

// User-supplied StarDict files, separate from downloaded dictionaries.
// Preparation writes derived indexes beside the files, on a worker.
class FolderDictionaries final : public QObject, public DictionaryService
{
public:
    static void prepare(const QString &directory, const std::function<bool()> &cancelled = {});
    explicit FolderDictionaries(QString directory,
                                std::unique_ptr<DictionaryService> fallback = {});

    explicit FolderDictionaries(FolderDictionaryScan &scan,
                                std::unique_ptr<DictionaryService> fallback = {});

    QVector<DictionaryChoice> choices() const override;

    QString preferredDictionary(const QString &language) const override
    {
        return fallback ? fallback->preferredDictionary(language) : QString();
    }

    void setLanguage(const QString &language) override
    {
        if (fallback)
            fallback->setLanguage(language);
    }

    bool select(const QString &book, const QString &id, QString *error) override;
    DictionaryResult lookup(const QString &book, const QString &word) override;

private:
    QString directory, activeId;
    QVector<DictionaryChoice> entries;
    QHash<QString, QString> selected;
    std::unique_ptr<StarDict> active;
    std::unique_ptr<DictionaryService> fallback;
};
} // namespace kobalt
