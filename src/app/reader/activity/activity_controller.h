#pragma once
#include "app/reader/controllers/overlay_manager.h"
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVector>
#include <functional>
#include <memory>

class QDate;
class QJsonObject;
class QRect;
class QSize;
class QWidget;

namespace kobalt {
class ActivityRecordStore;
class ActivityView;
class ChapterGraph;
class ReadingBook;
struct ReaderNotice;

namespace activity {
struct BookTotal;
}

namespace library {
class CoverThumbnails;
}

namespace ui {
class ModalOverlay;
}

namespace reader {
class PreferencesStore;

// One per open book. The caption and pending edits survive overlay rebuilds.
// The window owns the widgets and calls detach() before deleting them.
class ActivityController final : public QObject
{
public:
    ActivityController(ReadingBook &book, std::function<qint64()> clock,
                       std::function<void()> refresh,
                       std::function<void(const ReaderNotice &)> showNotice);
    ~ActivityController() override;

    void attach(ChapterGraph &stats);
    void detach();
    bool available(const QJsonObject &preferences) const;

    const QString &caption() const { return lastCaption; }

    void load();

    void open(QWidget *parent, const std::function<QRect()> &bounds,
              const std::function<bool()> &colorDisplay, const QJsonObject &preferences,
              PreferencesStore &preferenceStore);
    bool isOpen() const;
    QWidget *view() const;
    bool ownsPageButtons(const QWidget *target) const;
    void addOverlays(OverlayManager::Inventory &inventory) const;

private:
    QDate currentDate() const;
    QString currentBookKey() const;
    void close();
    void showWelcome(PreferencesStore &preferenceStore);
    void hideBook(const QString &key, bool hidden);
    void deleteBook(const QString &key, const QString &title);
    void finishEdit(bool ok);
    void mapBook(const QString &key);
    void loadCovers(const QVector<activity::BookTotal> &books, QSize size);

    ReadingBook &book;
    const std::function<qint64()> clock;
    const std::function<void()> refresh;
    const std::function<void(const ReaderNotice &)> showNotice;
    QString lastCaption;
    std::unique_ptr<ActivityRecordStore> store;
    std::unique_ptr<library::CoverThumbnails> covers;
    QPointer<ChapterGraph> graph;
    QPointer<ActivityView> panel;
    QPointer<ui::ModalOverlay> welcomeNotice, deleteDialog;
    quint64 visit = 0, bookRequest = 0;
};
} // namespace reader
} // namespace kobalt
