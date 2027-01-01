#pragma once
#include "app/reader/controllers/overlay_manager.h"
#include <QPointer>
#include <QHash>
#include <QObject>
#include <QPoint>
#include <QRect>
#include <QStringList>
#include <QVector>
#include <atomic>
#include <functional>
#include <memory>

class QUrl;

namespace kobalt {
struct LinkDetails;
class LinkPanel;
class ReaderSession;
class ReadingPage;
class SearchPanel;

namespace ui {
class ChoiceModal;
class PageScrubber;
class PanelTiming;
} // namespace ui

namespace reader {
// One controller per open book. The panel references outlive the controller.
// Rebuilding the controls drops search results but keeps passage history.
class NavigationController final : public QObject
{
public:
    NavigationController(ReaderSession &session, std::function<bool()> inactive,
                         OverlayPiece<LinkPanel> &linkPanel,
                         OverlayPiece<SearchPanel> &searchPanel);
    ~NavigationController() override;

    struct LinkActions
    {
        std::function<void()> dismissLookup, hideReveal, blockRotation;
        std::function<bool()> hidden;
        std::function<void(QPoint, quint32)> replayTap;
        std::function<void(const LinkDetails &, QRect, ui::PanelTiming &)> present;
        std::function<void()> updateReturn, settled;
    };

    // Install once, before the reading page accepts input.
    LinkActions links;
    bool openLink(ReadingPage &page, QPoint point, const QString &mode, bool direct,
                  quint32 sourceTime, bool moreFootnotes);

    bool linkPending() const { return resolving; }

    bool linksActive() const;
    void cancelLink();
    // Only a visible footnote needs a page refresh when dismissed.
    bool dismissLinks();
    QWidget *openWebsite(QWidget &window, const QString &target, std::function<bool()> available,
                         std::function<bool(const QUrl &)> open);
    QWidget *offerSection(QWidget &window, std::function<void()> go);
    QWidget *linkDialog() const;

    // The link confirmation, scrubber and panels occupy
    // different positions among the other features' widgets.
    void addLinkOverlay(OverlayManager::Inventory &inventory) const;
    void addControls(OverlayManager::Inventory &inventory) const;
    void addPanels(OverlayManager::Inventory &inventory) const;
    void detachPanels();
    void resetPanels();

    void attachScrubber(ui::PageScrubber &scrubber, ReadingPage &page,
                        std::function<QStringList()> bookmarkPositions,
                        std::function<void(bool jumped)> accepted);
    // Call before the window discards the scrubber. In-flight
    // previews keep a guarded pointer to the original scrubber only.
    void detachControls();

    bool goToPassage(const QString &target, bool pinnedShortcut, const QString &noteReference = {});
    bool goToContents(const QString &value, bool auxiliary);
    bool passageFrame() const;
    void finishPassage();

    struct SearchOrigin
    {
        QString position, printedPage, noteReference;
        int page = 0;
        void applyTo(SearchPanel &panel) const;
    };

    // Detach panel callbacks before discarding the overlay. Hiding the
    // results to visit a match still allows its highlight to arrive.
    void attachSearch(SearchPanel &panel, std::function<void(bool jumped)> dismiss,
                      std::function<bool()> readerHidden);
    // Reopening results keeps the original scope. A dictionary query starts a new trip.
    const SearchOrigin &prepareSearch(const QString &query);
    void refreshSearchPagination(SearchPanel &panel);
    void finishSearchHit(ReadingPage &page);
    // Stopping the worker leaves the origin and results available for a return.
    void stopSearch();

    void clearSearchReturn() { returnToSearchResults = false; }

    // The host can reuse this panel for another book after the session has retired.
    void releaseSearch(SearchPanel &panel);

    bool hasReturn() const { return returnToSearchResults || !linkHistory.isEmpty(); }

    void returnToOrigin(const std::function<void()> &openSearch,
                        const std::function<void()> &finishJump);
    void stay();

    struct ReturnAction
    {
        QString text, note, compact, chapter;
    };

    ReturnAction returnAction(bool publisherPages, bool compactLabel,
                              const QString &secondaryStyle);
    QStringList historyPositions() const;
    void updatePrintedPages(const QHash<QString, QString> &labels);

private:
    ReaderSession &session;
    OverlayPiece<LinkPanel> &linkPanel;
    OverlayPiece<SearchPanel> &searchPanel;
    void trackConfirmation(ui::ChoiceModal *dialog);
    QPointer<ui::ChoiceModal> confirmation;
    QPointer<ui::PageScrubber> attachedScrubber;
    const std::function<bool()> inactive;
    // The engine worker polls only this token, never the controller or its widgets.
    std::shared_ptr<std::atomic<quint64>> linkEpoch = std::make_shared<std::atomic<quint64>>(0);
    bool resolving = false;
    SearchOrigin searchOrigin;

    struct SearchRange
    {
        QString start, end;
    };

    SearchRange pendingSearchHit;
    quint64 searchEpoch = 0;
    std::function<bool()> readerHidden;
    bool currentSearch(quint64 epoch) const;
    void captureSearchOrigin();
    void invalidateSearch();
    bool returnToSearchResults = false;
    int returningTo = -1;

    struct LinkVisit
    {
        QString position;
        int page;
        QString chapter;
        bool pinnedShortcut = false;
        QString printedPage = {};
        quint64 layout = 0;
        bool counting = false;
        // The start of the page that holds the position in this layout. Empty
        // while unknown; `asked` is the page that was shown at the last lookup.
        QString pageStart = {}, noteReference = {}, asked = {};
    };

    bool atPassage(const QString &position, const QString &noteReference) const;
    // The page on screen, as a place to return to after a jump.
    LinkVisit currentVisit(bool pinnedShortcut = false) const;
    void refreshReturnPage(int index);
    // The newest visit on another page, or -1 if they are all on this page.
    int returnIndex() const;
    QVector<LinkVisit> linkHistory;
    LinkVisit pendingPassage{};
};
} // namespace reader
} // namespace kobalt
