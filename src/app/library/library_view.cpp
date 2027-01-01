#include "ui/controls/panel.h"
#include "ui/controls/buttons/caption_dropdown.h"
#include "library_view.h"
#include "transfer_dialog.h"
#include "ui/controls/text.h"
#include "ui/style/widget_theme.h"
#include "library_settings.h"
#include "support/qt_compat.h"
#include "book_pages.h"
#include "library_action_button.h"
#include "sort_sheet.h"
#include "folder_page.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/word_icons.h"
#include "ui/controls/loading.h"
#include "ui/controls/paging.h"
#include "ui/controls/text_field.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/dialogs/action_menu.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/private_text.h"
#include "app/reader/dictionaries/word_list.h"
#include "app/reader/dictionaries/word_page.h"
#include "publication/publication.h"
#include "publication/book_provider.h"
#include "storage/annotation_database.h"
#include "settings/features.h"
#include "settings/preferences.h"
#include "storage/reader_storage.h"
#include "storage/saved_words.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/strings.h"
#include "support/percentage_text.h"
#include <QPointer>
#include <utility>
#include <QFile>
#include <QGuiApplication>
#include <QInputMethod>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScroller>
#include <QTimer>
#include <QVBoxLayout>

namespace kobalt::library {
namespace chrome = ui::metrics::chrome;
using ui::Px;
using ui::TextPx;

namespace metrics {
// Library sizes in pixels of a 300 ppi screen, like the reader's.
inline constexpr Px modeWidth{ 104 };
// Keep onboarding readable in a wide library and scrollable on short screens.
// Its text grows with large text; the buttons keep their height.
inline constexpr Px emptyMargin{ 54 }, emptyWidth{ 800 }, buttonHeight{ 108 };
inline constexpr TextPx message{ 56 }, body{ 30 };
inline constexpr int throttleMilliseconds = 1000;
} // namespace metrics

// The view behind each toolbar cell, in toolbar order.
constexpr View modeViews[] = { View::Home, View::List, View::Grid };

namespace {
class LibrarySearchEdit final : public ui::TextField
{
public:
    using TextField::TextField;

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        // The canvas forwards taps as mouse events. Qt only assigns click
        // focus automatically for a spontaneous mouse press.
        setFocus(Qt::MouseFocusReason);
        TextField::mousePressEvent(event);
    }
};

QString countText(int count)
{
    return count == 1 ? strings::get("library.count_one")
                      : strings::get("library.count").arg(count);
}

} // namespace

LibraryView::LibraryView(const Index &index, std::function<QString(const QString &)> coverPath,
                         QWidget *parent, QString fixedBookFolder)
    : ui::Panel(parent),
      index(index),
      fixedBookFolder(std::move(fixedBookFolder)),
      displayedFolder(index.restrictedFolder),
      coverPath(coverPath)
{
    setObjectName("library");
    setAttribute(Qt::WA_StyledBackground);
    ui::styleRoot(this);
    const auto cell = [this](ui::ControlIcon icon, const char *name, const QString &label) {
        auto *button = new ui::CellButton(icon, this);
        button->setObjectName(name);
        button->setProperty("themed_icon", true);
        button->setAccessibleName(label);
        button->setRule(Qt::LeftEdge);
        return button;
    };
    search = cell(ui::ControlIcon::Search, "librarySearch", strings::get("library.search"));
    more = cell(ui::ControlIcon::More, "libraryMore", strings::get("library.more"));
    closeSearch = cell(ui::ControlIcon::Close, "libraryCloseSearch",
                       strings::get("library.close_search"));
    closeSearch->hide();
    query = new LibrarySearchEdit(this);
    query->setObjectName("librarySearchQuery");
    query->setMaxLength(128);
    query->setPlaceholderText(strings::get("library.search_placeholder"));
    query->setInputMethodHints(Qt::ImhNoPredictiveText);
    ui::setLook(query,
                ui::looks::font(chrome::queryText).unedged().padded(0).filled(ui::Tone::Paper));
    query->hide();
    matches = new ui::InterfaceLabel(this);
    matches->setObjectName("libraryMatches");
    matches->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    ui::setTreeLook(matches, ui::looks::font(chrome::countText).captionInk().transparent());
    matches->hide();
    // Home first, then the views that list every book.
    const char *modeNames[] = { "libraryViewHome", "libraryViewList", "libraryViewGrid" };
    const char *modeLabels[] = { "library.view_home", "library.view_list", "library.view_grid" };
    const ui::ControlIcon modeIcons[] = { ui::ControlIcon::Home, ui::ControlIcon::Rows,
                                          ui::ControlIcon::Grid };
    for (int i = 0; i < 3; ++i) {
        auto *mode = cell(modeIcons[i], modeNames[i], strings::get(modeLabels[i]));
        mode->setCheckable(true);
        modes.append(mode);
        connect(mode, &QPushButton::clicked, this, [this, i] {
            auto settings = this->index.settings;
            closeOverlay();
            settings.view = modeViews[i];
            applySettings(settings);
        });
    }
    sort = new ui::CaptionDropdown(this);
    sort->setObjectName("librarySort");
    sort->setLabel(strings::get("library.sort_heading"));
    progress = new ui::LoadingIndicator(ui::LoadingIndicator::Style::Squares, this);
    progress->setObjectName("libraryScanProgress");
    progress->hide();
    pages = new BookPages(coverPath, this);
    browse = libraryActionButton(pages, {}, "libraryBrowseAll", true);
    connect(browse, &QPushButton::clicked, this, [this] {
        auto settings = this->index.settings;
        settings.view = View::Grid;
        settings.hideFinished = false;
        applySettings(settings);
    });
    pager = new ui::PagerBar(this, "library");
    empty = buildEmpty();
    throttle = new QTimer(this);
    throttle->setSingleShot(true);
    throttle->setInterval(metrics::throttleMilliseconds);
    connect(throttle, &QTimer::timeout, this, [this] { rebuild(true); });

    connect(search, &QPushButton::clicked, this, [this] { setSearching(true); });
    connect(closeSearch, &QPushButton::clicked, this, [this] { setSearching(false); });
    connect(query, &QLineEdit::textChanged, this, [this] { rebuild(false); });
    connect(query, &QLineEdit::returnPressed, this, &LibraryView::hideSearchKeyboard);
    connect(more, &QPushButton::clicked, this, &LibraryView::showMoreSheet);
    connect(sort, &QPushButton::clicked, this, [this] {
        if (sortSheet && sortSheet->isVisible()) {
            closeOverlay();
            return;
        }
        hideSearchKeyboard();
        if (!sortSheet) {
            sortSheet = new SortSheet(this->index.settings, this);
            setDark(dark);
            sortSheet->chosen = [this](const Settings &settings) {
                applySettings(settings);
                closeOverlay();
            };
        }
        sortSheet->open();
    });
    pages->openRequested = [this](const QString &key) { openListedBook(key); };
    pages->holdRequested = [this](const QString &key) { showBookMenu(key); };
    const auto turn = [this](int direction) {
        if (pages->pageCount() <= 1)
            return;
        pages->setPage(pager->turnTarget(direction));
        // A scanner update may have arrived since the last throttled redraw.
        if (refreshPending) {
            rebuild(true);
            return;
        }
        pager->setPage(pages->currentPage(), pages->pageCount(), {}, true);
        pages->update();
    };
    pages->turnRequested = turn;
    pager->onTurn(this, turn);
    setDark(false);
    rebuild(false);
}

LibraryView::~LibraryView()
{
    searching = false;
    // The word store finishes its queued words before it goes.
    mainthread::AllowBlocking allow("library save");
    savedWords.reset();
}

void LibraryView::setKeyboardFactory(KeyboardFactory factory)
{
    keyboard = factory ? factory(this, query) : nullptr;
    if (!keyboard)
        return;
    if (auto *panel = keyboard->panelWidget()) {
        panel->installEventFilter(this);
        keyboard->setSubmitText(strings::get("library.show_results"));
    } else {
        keyboard->setSubmitText(strings::get("search_panel.search"));
    }
    keyboard->submitted = [this] { hideSearchKeyboard(); };
    if (searching)
        keyboard->show();
}

QWidget *LibraryView::buildEmpty()
{
    // Short windows, such as a phone in landscape, scroll this page.
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName("libraryEmpty");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QScroller::grabGesture(scroll->viewport(), QScroller::LeftMouseButtonGesture);
    auto *page = new QWidget;
    page->setObjectName("libraryEmptyPage");
    auto *outer = new QVBoxLayout(page);
    outer->setContentsMargins(metrics::emptyMargin, metrics::emptyMargin, metrics::emptyMargin,
                              metrics::emptyMargin);
    auto *content = new QWidget(page);
    content->setMaximumWidth(metrics::emptyWidth);
    content->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto *column = new QVBoxLayout(content);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    outer->addStretch(1);
    auto *across = new QHBoxLayout;
    across->addStretch(1);
    across->addWidget(content, 100);
    across->addStretch(1);
    outer->addLayout(across);
    outer->addStretch(2);
    auto *message = new kobalt::ui::InterfaceLabel(strings::get("library.empty_title"), page);
    message->setObjectName("libraryEmptyTitle");
    // Italic glyphs overhang the label's text metrics on both axes.
    message->setMargin(ui::px(8));
    message->setWordWrap(true);
    message->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    ui::setTreeLook(message, ui::looks::brand(metrics::message, true).transparent());
    column->addWidget(message);
    column->addSpacing(ui::px(24));
    const auto instructions = fixedBookFolder.isEmpty()
            ? strings::get("library.empty_body")
            : strings::get("library.fixed_folder_body").arg(fixedBookFolder);
    auto *body = new kobalt::ui::InterfaceLabel(instructions, page);
    body->setObjectName("libraryEmptyBody");
    body->setWordWrap(true);
    body->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    ui::setTreeLook(body, ui::looks::font(metrics::body).captionInk().transparent());
    column->addWidget(body);
    column->addSpacing(ui::px(40));
    const auto button = [this, page, column](const QString &text, const char *name, bool primary,
                                             std::function<void()> action) {
        auto *created = libraryActionButton(page, text, name, primary);
        created->setMinimumHeight(metrics::buttonHeight);
        column->addWidget(created);
        column->addSpacing(ui::metrics::spacing::row);
        connect(created, &QPushButton::clicked, this, std::move(action));
    };
    // A host picker can enter a nested event loop. Finish the button release
    // and restore its painting before opening one.
    if (fixedBookFolder.isEmpty()) {
        button(strings::get("library.open_book"), "libraryOpenBook", true, [this] {
            if (openFile)
                QTimer::singleShot(0, this, openFile);
        });
        button(strings::get("library.add_folder"), "libraryChooseFolder", false, [this] {
            if (addFolder)
                QTimer::singleShot(0, this, addFolder);
        });
    } else {
        button(strings::get("library.rescan_books"), "libraryRescanBooks", true, [this] {
            if (rescan)
                rescan();
        });
    }
    scroll->setWidget(page);
    scroll->hide();
    return scroll;
}

void LibraryView::refresh(bool value, int count, bool immediate)
{
    if (moreSheet && moreSheet->isVisible() && (immediate || scanning != value))
        refreshTransferAvailability();
    scanning = value;
    found = count;
    // A rescan can change which books the Library is allowed to show.
    // Discard the old rows and their actions before the next tap.
    if (displayedFolder != index.restrictedFolder) {
        displayedFolder = index.restrictedFolder;
        throttle->stop();
        // A notice has no actions on the old rows, and the user must see it.
        if (!noticeAcknowledged)
            closeOverlay();
        if (wordList) {
            wordPage->hide();
            wordList->hide();
            // A word's removal prompt can still be a child of either panel.
            std::exchange(wordPage, nullptr)->deleteLater();
            std::exchange(wordList, nullptr)->deleteLater();
        }
        rebuild(false);
        return;
    }
    // During a scan, books arrive one by one. Redraw once a second at most.
    if (scanning && !immediate) {
        refreshPending = true;
        if (!throttle->isActive())
            throttle->start();
        return;
    }
    rebuild(true);
}

void LibraryView::setScanning(bool value, int count)
{
    const bool changed = scanning != value || found != count;
    scanning = value;
    found = count;
    if (!changed)
        return;
    if (!scanning) {
        throttle->stop();
        rebuild(true);
    } else if (!throttle->isActive())
        throttle->start();
}

void LibraryView::cacheCover(const Book &book, const QImage &image)
{
    pages->cacheCover(book, image);
}

QImage LibraryView::cachedCover(const QString &key, bool readFile) const
{
    const auto *book = visibleBook(key);
    if (!book || book->cover.isEmpty())
        return {};
    return pages->cachedCover(*book, readFile);
}

void LibraryView::setDark(bool value)
{
    dark = value;
    applyLibraryPalette(this, dark);
}

void applyLibraryPalette(QWidget *root, bool dark)
{
    const auto colors = ui::readerPalette(root->palette(), dark, ui::interfacePalette(root),
                                          ui::softerDividers(root));
    ui::WidgetTheme::setDark(root, dark);
    ui::applyReaderPalette(root, colors);
    for (auto *widget : root->findChildren<QWidget *>()) {
        ui::applyReaderPalette(widget, colors);
        if (auto *button = qobject_cast<QPushButton *>(widget))
            ui::refreshButtonIcon(button);
    }
    root->update();
}

void LibraryView::showNotice(const QString &title, const QString &message,
                             std::function<void()> acknowledged)
{
    closeOverlay();
    hideSearchKeyboard();
    auto *notice = new ui::NoticeModal(this, { message, title, {} },
                                       { strings::get("common.ok"), "libraryNoticeOk" });
    connect(notice->primaryButton(), &QPushButton::clicked, this, &LibraryView::dismissOverlay);
    showOverlay(notice);
    notice->dismissed = [this] { dismissOverlay(); };
    noticeAcknowledged = std::move(acknowledged);
}

void LibraryView::withdrawNotice()
{
    if (noticeAcknowledged)
        closeOverlay();
}

bool LibraryView::offerBooxRefresh(std::function<void()> apply)
{
    if (!apply || !isVisible() || !isEnabled() || general || searching || overlay
        || (sortSheet && sortSheet->isVisible()) || (moreSheet && moreSheet->isVisible())
        || (folderPage && folderPage->isVisible()) || (wordPage && wordPage->isVisible())
        || (wordList && wordList->isVisible()))
        return false;
    auto *modal = new ui::ChoiceModal(
            this,
            { strings::get("library.boox_refresh_offer"),
              strings::get("library.boox_refresh_title"),
              {} },
            { strings::get("library.boox_refresh_later"), "libraryChoiceCancel" },
            { strings::get("common.apply"), "libraryChoiceConfirm" });
    connect(modal->secondaryButton(), &QPushButton::clicked, this, &LibraryView::closeOverlay);
    connect(modal->primaryButton(), &QPushButton::clicked, this, [this, apply = std::move(apply)] {
        const auto action = apply;
        closeOverlay();
        action();
    });
    showOverlay(modal);
    return true;
}

void LibraryView::showOverlay(ui::ModalOverlay *modal)
{
    overlay = modal;
    modal->dismissed = [this] { closeOverlay(); };
    setDark(dark);
    modal->setGeometry(rect());
    modal->show();
    modal->raise();
    modal->setFocus();
}

// Resume after the old Sync client has retired and the host has applied the saved theme.
void LibraryView::finishSettingsForOpen(QObject *host, std::function<void(bool)> ready)
{
    if (!general) {
        ready(true);
        return;
    }
    general->finishForOpen([host, ready](bool ok) {
        qt::invoke(host, [ready, ok] { ready(ok); }, Qt::QueuedConnection);
    });
}

void LibraryView::prepareForSleep()
{
    if (general)
        general->prepareForSleep();
}

void LibraryView::pageButton(int direction)
{
    if (transferDialog) {
        ui::turnVisiblePageControl(transferDialog, direction);
        return;
    }
    if (!isVisible() || !isEnabled() || overlay || (sortSheet && sortSheet->isVisible()))
        return;
    if (moreSheet && moreSheet->isVisible()) {
        ui::turnVisiblePageControl(moreSheet, direction);
        return;
    }
    if (general) {
        general->pageButton(direction);
        return;
    }
    ui::turnVisiblePageControl(
            folderPage && folderPage->isVisible() ? static_cast<QWidget *>(folderPage) : this,
            direction);
}

bool LibraryView::dismiss()
{
    if (transferDialog) {
        transferDialog->cancelTermination();
        return true;
    }
    if (overlay || (sortSheet && sortSheet->isVisible()) || (moreSheet && moreSheet->isVisible())) {
        dismissOverlay();
        return true;
    }
    if (general) {
        general->dismiss();
        return true;
    }
    if (folderPage && folderPage->isVisible()) {
        folderPage->hide();
        return true;
    }
    if (wordPage && wordPage->isVisible()) {
        wordPage->hide();
        return true;
    }
    if (wordList && wordList->isVisible()) {
        wordList->hide();
        return true;
    }
    if (searching) {
        setSearching(false);
        return true;
    }
    return false;
}

void LibraryView::dismissOverlay()
{
    const auto acknowledged = std::exchange(noticeAcknowledged, {});
    closeOverlay();
    if (acknowledged)
        acknowledged();
}

void LibraryView::closeOverlay()
{
    noticeAcknowledged = {};
    if (sortSheet && sortSheet->isVisible())
        sortSheet->hide();
    if (moreSheet)
        moreSheet->hide();
    if (overlay) {
        overlay->hide();
        overlay->deleteLater();
        overlay = nullptr;
    }
}

void LibraryView::applySettings(const Settings &settings)
{
    // The host updates the index and refreshes the view synchronously.
    pages->resetPage();
    if (settingsChanged)
        settingsChanged(settings);
    else
        rebuild(false);
}

void LibraryView::hideSearchKeyboard()
{
    if (!searching)
        return;
    query->finishComposition();
    ui::clearQueryFocus(query);
    if (keyboard)
        keyboard->hide();
    else
        QGuiApplication::inputMethod()->hide();
}

void LibraryView::setSearching(bool value)
{
    searching = value;
    if (!value)
        query->discardComposition();
    query->setVisible(value);
    closeSearch->setVisible(value);
    search->setVisible(!value);
    if (value) {
        closeOverlay();
        query->setFocus();
        if (keyboard)
            keyboard->show();
        else
            QGuiApplication::inputMethod()->show();
    } else {
        query->clear();
        if (keyboard)
            keyboard->hide();
        else
            QGuiApplication::inputMethod()->hide();
    }
    rebuild(false);
}

void LibraryView::rebuild(bool keepPage)
{
    throttle->stop();
    refreshPending = false;
    DiagnosticOperation timing("library-list-layout");
    if (folderPage && folderPage->isVisible())
        folderPage->refresh();
    const auto &settings = index.settings;
    const bool noLibrary = !scanning
            && (fixedBookFolder.isEmpty() ? index.folders.isEmpty() : !searching)
            && index.visibleCount() == 0;
    const auto text = searching ? query->text() : QString();
    pages->rebuild(index, text, keepPage, scanning);
    for (int i = 0; i < modes.size(); ++i)
        modes[i]->setChecked(settings.view == modeViews[i]);
    SortSheet::updateCaption(*sort, settings, scanning, found);
    if (scanning && !progress->isRunning())
        progress->start(0);
    else if (!scanning)
        progress->stop();
    const int count = pages->bookCount();
    matches->setVisible(searching && !text.trimmed().isEmpty());
    if (!matches->isHidden())
        matches->setText(strings::get(count == 1 ? "search_panel.match" : "search_panel.matches")
                                 .arg(strings::count(count)));
    const int total = settings.view == View::Home && !count && !searching && !scanning
            ? index.visibleCount()
            : 0;
    browse->setVisible(total > 0);
    if (total)
        browse->setText(total == 1 ? strings::get("library.browse_one")
                                   : strings::get("library.browse_all").arg(total));
    arrange();
    empty->setVisible(noLibrary);
    sort->setVisible(!noLibrary);
    for (auto *mode : modes)
        mode->setVisible(!noLibrary);
    sort->update();
    pages->QWidget::update();
    QWidget::update();
}

void LibraryView::arrange()
{
    const int bar = chrome::actionHeight - chrome::heavyRule;
    int x = width();
    if (!searching) {
        x -= chrome::cellWidth;
        more->setGeometry(x, 0, chrome::cellWidth, bar);
    }
    more->setVisible(!searching);
    x -= chrome::cellWidth;
    (searching ? static_cast<QWidget *>(closeSearch) : static_cast<QWidget *>(search))
            ->setGeometry(x, 0, chrome::cellWidth, bar);
    if (!matches->isHidden()) {
        const int label = qMin(x / 2, matches->sizeHint().width());
        x -= label + chrome::inset;
        matches->setGeometry(x, 0, label, bar);
    }
    query->setGeometry(0, 0, qMax(1, x), bar);
    query->setTextMargins(chrome::inset, 0, chrome::inset, 0);
    const int toolbarTop = chrome::actionHeight;
    for (int i = 0; i < modes.size(); ++i)
        modes[i]->setGeometry(width() - (modes.size() - i) * metrics::modeWidth, toolbarTop,
                              metrics::modeWidth,
                              chrome::toolStripHeight - ui::metrics::control::border);
    sort->setGeometry(0, toolbarTop, qMax(1, width() - modes.size() * metrics::modeWidth),
                      chrome::toolStripHeight - ui::metrics::control::border);
    const auto hint = progress->sizeHint();
    // As the reader's tabs drop labels that do not fit, scan progress gives
    // way to a caption that large text makes too wide to sit beside it.
    const bool squares = sort->reserveProgress(hint.width());
    progress->setGeometry(chrome::inset, toolbarTop + (chrome::toolStripHeight - hint.height()) / 2,
                          hint.width(), hint.height());
    progress->setVisible(squares);
    layoutBooks();
    if (!browse->isHidden()) {
        const int room = width() - 2 * chrome::inset;
        const int buttonWidth = qMin(room, int(metrics::emptyWidth));
        const int messageHeight = ui::wrappedInterfaceTextHeight(
                strings::get("library.home_empty"), ui::interfaceFont(chrome::labelText), room);
        browse->setGeometry((width() - buttonWidth) / 2,
                            pages->height() / 3 + messageHeight / 2 + ui::metrics::spacing::gutter,
                            buttonWidth, metrics::buttonHeight);
    }
    empty->setGeometry(0, chrome::actionHeight, width(), qMax(1, height() - chrome::actionHeight));
    if (folderPage)
        folderPage->setGeometry(rect());
    if (general)
        general->setGeometry(rect());
    if (wordList) {
        wordList->setGeometry(rect());
        wordPage->setGeometry(rect());
    }
    if (overlay)
        overlay->setGeometry(rect());
}

bool LibraryView::eventFilter(QObject *object, QEvent *event)
{
    if (searching && keyboard && object == keyboard->panelWidget()
        && (event->type() == QEvent::Show || event->type() == QEvent::Hide
            || event->type() == QEvent::Move || event->type() == QEvent::Resize)) {
        pages->keepFirstBook();
        layoutBooks();
    }
    return Panel::eventFilter(object, event);
}

void LibraryView::layoutBooks()
{
    const auto *panel = searching && keyboard ? keyboard->panelWidget() : nullptr;
    const bool typing = panel && panel->isVisible();
    const int top =
            chrome::actionHeight + chrome::toolStripHeight + (pages->isList() ? 0 : ui::px(8));
    // The keyboard covers the pager. Use the whole preview for results.
    const int room = height() - top;
    const int bottom = typing                 ? panel->y()
            : pages->needsPager(size(), room) ? height() - chrome::actionHeight
                                              : height();
    const int available = bottom - top;
    pages->setVisible(!typing || available >= ui::metrics::list::threeLines);
    pages->setGeometry(0, top, width(), qMax(1, available));
    pager->setGeometry(0, height() - chrome::actionHeight, width(), chrome::actionHeight);
    const int count = pages->pageCount();
    pager->setPage(pages->currentPage(), count, {}, true);
}

void LibraryView::resizeEvent(QResizeEvent *)
{
    pages->invalidateLayout();
    rebuild(true);
    if (keyboard)
        keyboard->place();
}

void LibraryView::hideEvent(QHideEvent *event)
{
    if (keyboard)
        keyboard->hide();
    ui::Panel::hideEvent(event);
}

void LibraryView::paintEvent(QPaintEvent *event)
{
    ui::Panel::paintEvent(event);
    QPainter painter(this);
    // The reader style sheet on this root widget keeps its own text color, so
    // take the ink from the theme rather than the palette.
    const auto &ink = ui::themeColors(this).ink;
    painter.fillRect(0, chrome::actionHeight - chrome::heavyRule, width(), chrome::heavyRule, ink);
    painter.fillRect(0,
                     chrome::actionHeight + chrome::toolStripHeight - ui::metrics::control::border,
                     width(), ui::metrics::control::border, ui::dividerColor(this));
    if (searching)
        return;
    const int bar = chrome::actionHeight - chrome::heavyRule;
    const int left = chrome::inset;
    // Search and More take the right of the header.
    const int right = width() - 2 * chrome::cellWidth - chrome::inset;
    auto titleFont = ui::brandFont(chrome::titleText);
    painter.setFont(titleFont);
    painter.setPen(ink);
    const auto heading = strings::get("library.title");
    const int titleWidth =
            qMin(ui::interfaceTextWidth(heading, painter.font()), qMax(1, right - left));
    ui::drawInterfaceText(painter, QRect(left, 0, titleWidth, bar),
                          ui::elideInterfaceText(heading, painter.font(), qMax(1, right - left)),
                          Qt::AlignLeft | Qt::AlignVCenter);
    const int shown = index.visibleCount();
    painter.setFont(ui::interfaceFont(chrome::countText));
    painter.setPen(ui::noteColor(this));
    const int countLeft = left + titleWidth + ui::px(24);
    if (right > countLeft)
        ui::drawInterfaceText(
                painter, QRect(countLeft, 0, right - countLeft, bar),
                ui::elideInterfaceText(countText(shown), painter.font(), right - countLeft),
                Qt::AlignRight | Qt::AlignVCenter);
}

bool LibraryView::inScope(const QString &key) const
{
    return index.restrictedFolder.isEmpty() || key.startsWith(index.restrictedFolder + '/');
}

const Book *LibraryView::visibleBook(const QString &key) const
{
    const auto found = index.books.constFind(key);
    if (found == index.books.constEnd() || found->hidden || !inScope(key))
        return nullptr;
    return &found.value();
}

void LibraryView::openListedBook(const QString &key)
{
    if (!visibleBook(key))
        return;
    closeOverlay();
    if (openBook)
        openBook(key);
}

void LibraryView::showBookMenu(const QString &key)
{
    closeOverlay();
    const auto *found = visibleBook(key);
    if (!found)
        return;
    const auto &book = *found;
    const auto header = BookPages::menuHeader(
            book, book.cover.isEmpty() ? QImage() : QImage(coverPath(book.cover)), this);
    const auto status = book.status();
    QVector<ui::ActionMenuItem> items{ ui::actionItem(
            strings::get(status == Status::New ? "library.start_reading"
                                               : "library.continue_reading"),
            "libraryBookMenuOpen", ui::ControlIcon::Dictionary,
            [this, key] { openListedBook(key); }) };
    // A device catalogue owns the reading status and membership of its books.
    if (book.nativeId.isEmpty() && status != Status::Finished)
        items.append(ui::actionItem(strings::get("library.mark_finished"), "libraryBookMenuMark",
                                    ui::ControlIcon::Check, [this, key] {
                                        if (markBook)
                                            markBook(key, Book::Mark::Finished);
                                    }));
    // The host resets the book's settings and position before marking it unread.
    if (book.nativeId.isEmpty() && status != Status::New)
        items.append(ui::actionItem(strings::get("library.mark_unread"), "libraryBookMenuUnread",
                                    ui::ControlIcon::Undo, [this, key] {
                                        if (markBook)
                                            markBook(key, Book::Mark::Unread);
                                    }));
    if (book.nativeId.isEmpty())
        items.append(ui::actionItem(strings::get("library.remove_book"), "libraryBookMenuRemove",
                                    ui::ControlIcon::Trash, [this, key] { confirmRemove(key); }));
    showMenu(new ui::ActionMenu(this, header, items), "libraryBookMenu");
}

void LibraryView::showMenu(ui::ActionMenu *menu, const char *name)
{
    hideSearchKeyboard();
    menu->setObjectName(name);
    overlay = menu;
    menu->dismissed = [this] { closeOverlay(); };
    setDark(dark);
    menu->setGeometry(rect());
    // The book's menu is modal: a patterned backdrop covers the library.
    menu->setDimmed(true);
    menu->fitCard();
    menu->show();
    menu->raise();
    menu->setFocus();
}

void LibraryView::confirmRemove(const QString &key)
{
    closeOverlay();
    if (!index.books.contains(key))
        return;
    const auto &book = index.books[key];
    const auto *descriptionKey = book.folder.isEmpty()
            ? (singleBooksAreCopies ? strings::key("library.remove_copy_description")
                                    : strings::key("library.remove_single_book_description"))
            : strings::key("library.remove_book_description");
    const auto title = book.displayTitle();
    const auto question = strings::get("library.remove_book_title");
    auto *modal =
            new ui::ChoiceModal(this, { strings::get(descriptionKey), question.arg(title), {} },
                                { strings::get("common.cancel"), "libraryRemoveCancel" },
                                { strings::get("library.remove"), "libraryRemoveConfirm" });
    // The heading cannot be paged. Shorten only the book title if the card
    // still overflows after using the extra width in landscape.
    modal->resized = [modal, title, question] {
        if (modal->card()->height() <= modal->height())
            return;
        auto *label = modal->titleLabel();
        label->setText(question.arg(
                ui::elideInterfaceText(title.simplified(), label->font(), label->width())));
        modal->fitCard();
    };
    overlay = modal;
    connect(modal->secondaryButton(), &QPushButton::clicked, this, &LibraryView::closeOverlay);
    connect(modal->primaryButton(), &QPushButton::clicked, this, [this, key] {
        closeOverlay();
        if (removeBook)
            removeBook(key);
    });
    modal->dismissed = [this] { closeOverlay(); };
    setDark(dark);
    modal->setGeometry(rect());
    modal->setDimmed(true);
    modal->show();
    modal->raise();
    modal->setFocus();
}

void LibraryView::refreshTransferAvailability(bool connected)
{
    auto *row = moreSheet && moreSheet->isVisible() ? moreSheet->action("libraryMoreTransfer")
                                                    : nullptr;
    if (!row || !transfer.disabledReason)
        return;
    const auto reason = connected ? transfer.disabledReason() : strings::get("transfer.offline");
    if (row->isEnabled() == reason.isEmpty() && row->accessibleDescription() == reason)
        return;
    row->setEnabled(reason.isEmpty());
    row->setAccessibleDescription(reason);
    row->update();
}

void LibraryView::showMoreSheet()
{
    if (moreSheet && moreSheet->isVisible()) {
        closeOverlay();
        return;
    }
    closeOverlay();
    const bool words = savedWords && features::enabled(readerPreferences(), features::Words);
    if (moreSheet
        && (moreSheetWords != words
            || bool(moreSheet->action("libraryMoreTransfer")) != bool(transfer.show))) {
        moreSheet->deleteLater();
        moreSheet = nullptr;
    }
    moreSheetWords = words;
    if (!moreSheet) {
        QVector<ui::ActionMenuItem> items;
        if (fixedBookFolder.isEmpty()) {
            items = {
                ui::actionItem(strings::get("library.add_folder"), "libraryMoreAddFolder",
                               ui::ControlIcon::FolderPlus,
                               [this] {
                                   if (addFolder)
                                       QTimer::singleShot(0, this, addFolder);
                               }),
                ui::actionItem(strings::get("library.open_book"), "libraryMoreOpenBook",
                               ui::ControlIcon::Dictionary,
                               [this] {
                                   if (openFile)
                                       QTimer::singleShot(0, this, openFile);
                               }),
                ui::actionItem(
                        strings::get("library.folders"), "libraryMoreFolders",
                        ui::ControlIcon::Folders, [this] { showFolders(); }, true),
            };
        } else {
            items.append(ui::actionItem(strings::get("library.rescan_books"), "libraryMoreRescan",
                                        ui::ControlIcon::Refresh, [this] {
                                            if (rescan)
                                                rescan();
                                        }));
        }
        if (transfer.show) {
            items.append(ui::actionItem(
                    strings::get("transfer.title"), "libraryMoreTransfer",
                    ui::ControlIcon::WifiHigh,
                    [this] {
                        const auto reason =
                                transfer.disabledReason ? transfer.disabledReason() : QString();
                        if (!reason.isEmpty()) {
                            showNotice(strings::get("transfer.title"), reason);
                            return;
                        }
                        transferDialog = transfer.show(this);
                        if (transferDialog)
                            setDark(dark);
                    },
                    true));
        }
        if (words)
            items.append(ui::actionItem(
                    strings::get("library.my_words"), "libraryMoreWords", ui::wordIcons::MyWords,
                    [this] { showWords(); }, true));
        if (chooseResourceFolder)
            items.append(ui::actionItem(
                    strings::get("library.resource_folders"), "libraryMoreResourceFolders",
                    ui::ControlIcon::Folders, [this] { showResourceFolders(); }, true));
        if (createSettings)
            items.append(ui::actionItem(
                    strings::get("settings.title"), "libraryMoreSettings",
                    ui::ControlIcon::Settings, [this] { showSettings(); }, true));
        if (openPocketBookIntegration)
            items.append(ui::actionItem(
                    strings::get("pocketbook.integration"), "libraryPocketBookIntegration",
                    ui::ControlIcon::Settings,
                    [this] {
                        closeOverlay();
                        QTimer::singleShot(0, this, openPocketBookIntegration);
                    },
                    true));
        if (exitApp)
            items.append(ui::actionItem(strings::get(exitToHome ? "reader.home" : "reader.exit"),
                                        "libraryMoreExit",
                                        exitToHome ? ui::ControlIcon::Home : ui::ControlIcon::Close,
                                        [this] { QTimer::singleShot(0, this, exitApp); }));
        moreSheet = new ui::ActionMenu(this, {}, items);
        moreSheet->setObjectName("libraryMoreSheet");
        moreSheet->dismissed = [this] { closeOverlay(); };
        moreSheet->setDimmed(true);
        setDark(dark);
    }
    moreSheet->setGeometry(rect());
    moreSheet->fitCard();
    moreSheet->show();
    refreshTransferAvailability();
    moreSheet->raise();
    moreSheet->setFocus();
}

void LibraryView::showResourceFolders()
{
    closeOverlay();
    auto *modal = new ui::NoticeModal(this,
                                      { strings::get("library.resource_folders_description"),
                                        strings::get("library.resource_folders"),
                                        {} },
                                      { strings::get("common.ok"), "libraryResourceFoldersClose" });
    modal->setObjectName("libraryResourceFolders");
    overlay = modal;
    const auto labels = resourceFolderLabels ? resourceFolderLabels() : QStringList();
    const char *keys[] = { "library.dictionary_folder", "library.font_folder",
                           "library.icon_folder" };
    for (int kind = 0; kind < 3; ++kind) {
        auto *row = new ui::ListRow(modal->card());
        row->setObjectName(QString("libraryResourceFolder%1").arg(kind));
        row->setTitle(strings::get(keys[kind]));
        const auto label = labels.value(kind);
        row->setDetail(label.isEmpty() ? strings::get("library.folder_not_selected") : label);
        row->setFixedHeight(row->sizeHint().height());
        row->setAccessory(ui::ListRow::Chevron{});
        if (!label.isEmpty()) {
            auto *clear = row->addAction(QString("libraryResourceFolderClear%1").arg(kind),
                                         strings::get("library.clear_folder"));
            connect(clear, &QPushButton::clicked, this, [this, kind] {
                if (chooseResourceFolder)
                    chooseResourceFolder(kind, true);
                showResourceFolders();
            });
        }
        connect(row, &QPushButton::clicked, this, [this, kind] {
            closeOverlay();
            if (chooseResourceFolder)
                chooseResourceFolder(kind, false);
        });
        modal->card()->rows()->insertWidget(modal->card()->rows()->count() - 1, row);
    }
    connect(modal->primaryButton(), &QPushButton::clicked, this, [this] { closeOverlay(); });
    modal->dismissed = [this] { closeOverlay(); };
    setDark(dark);
    modal->setGeometry(rect());
    modal->show();
    modal->raise();
    modal->setFocus();
}

void LibraryView::showSettings()
{
    if (general || !createSettings)
        return;
    general = createSettings();
    general->closed = [this] {
        general->hide();
        general->deleteLater();
        general = nullptr;
        more->setFocus();
    };
    general->setGeometry(rect());
    setDark(dark);
    general->open();
}

void LibraryView::showFolders()
{
    if (!folderPage) {
        folderPage = new FolderPage(index, this);
        folderPage->addRequested = [this] {
            if (addFolder)
                QTimer::singleShot(0, this, addFolder);
        };
        folderPage->rescanRequested = [this] {
            if (rescan)
                rescan();
        };
        folderPage->settingsRequested = [this](const Settings &settings) {
            if (settingsChanged)
                settingsChanged(settings);
        };
        folderPage->removeRequested = [this](const QString &key) {
            if (removeFolder)
                removeFolder(key);
        };
        setDark(dark);
    }
    folderPage->setGeometry(rect());
    folderPage->refresh();
    // Rows added by refresh take the theme too.
    setDark(dark);
    folderPage->show();
    folderPage->raise();
}

void LibraryView::setWordsDirectory(const QString &directory)
{
    if (directory.isEmpty() || !annotationDatabaseEnabled())
        return;
    savedWords = std::make_unique<SavedWords>(directory);
    if (savedWordsDirectory != directory)
        preferencesRead = false;
    savedWordsDirectory = directory;
    savedWords->changed = [this] {
        if (wordList && wordList->isVisible())
            showWords();
    };
}

const QJsonObject &LibraryView::readerPreferences()
{
    // A Kobalt Library without a host snapshot reads its profile once.
    if (!preferencesRead) {
        savedPreferences = savedWordsDirectory.isEmpty()
                ? QJsonObject()
                : storage::readPreferences(storage::Paths{ savedWordsDirectory }.preferences())
                          .object;
        preferencesRead = true;
    }
    return savedPreferences;
}

void LibraryView::showWords()
{
    if (!wordList) {
        wordList = new WordList(this, WordList::Scope::Library);
        wordList->back = [this] { wordList->hide(); };
        wordList->selected = [this](const SavedWord &word) { openWord(word); };
        wordList->removeRequested = [this](const SavedWord &word) {
            savedWords->removeKey(word.book, word.storedKey);
        };
        wordPage = new WordPage(this);
        wordPage->back = [this] { wordPage->hide(); };
        wordPage->removeRequested = [this](const SavedWord &word) {
            savedWords->removeKey(word.book, word.storedKey);
            wordPage->hide();
        };
        wordPage->passageRequested = [this](const SavedWord &word) {
            const auto key = bookFor(word);
            if (key.isEmpty() || !openPassage)
                return;
            wordPage->hide();
            wordList->hide();
            openPassage(key, word);
        };
        setDark(dark);
    }
    wordList->setGeometry(rect());
    // Without an open book, words use the default reading font, and their
    // definitions the dictionary font when Settings chose one.
    const auto &preferences = readerPreferences();
    const auto bookFamily =
            preferences.value("default_font_face").toString(QStringLiteral("Libron"));
    const auto dictionaryFamily = preferences.value("dictionary_font_face").toString();
    wordList->setExcerptFont(bookFamily);
    wordList->setGlossFont(dictionaryFamily.isEmpty() ? bookFamily : dictionaryFamily);
    wordPage->setFonts(bookFamily, dictionaryFamily,
                       preferences.value("dictionary_font_size").toInt(100),
                       appearance::dictionaryTextAlignment(
                               preferences.value("dictionary_alignment").toString()),
                       preferences.value("ui_added_weight").toInt());
    if (!wordList->isVisible())
        wordList->showLoading();
    wordList->show();
    wordList->raise();
    if (wordPage->isVisible())
        wordPage->raise();
    QPointer<LibraryView> guard(this);
    const auto folder = index.restrictedFolder;
    savedWords->load(
            {},
            [guard, folder](bool ok, QVector<SavedWord> words) {
                if (!guard || !guard->wordList || guard->index.restrictedFolder != folder)
                    return;
                if (!ok)
                    return guard->wordList->showLoadError();
                guard->wordList->setWords(std::move(words), guard->savedWords.get());
            },
            SavedWords::Fields::List, folder);
}

void LibraryView::openWord(const SavedWord &word)
{
    if (!inScope(word.sourceKey))
        return;
    wordPage->setGeometry(rect());
    wordPage->open(word, bookFor(word).isEmpty() ? QString() : strings::get("words.open_passage"));
    setDark(dark);
}

QString LibraryView::bookFor(const SavedWord &word) const
{
    if (!inScope(word.sourceKey))
        return {};
    // A provider preview can read the entire file. Match these books and
    // Android documents by key and check the fingerprint on opening. The
    // EPUB directory also lets us find a local book the user moved.
    const auto matches = [&word](const QString &key) {
        if (!key.startsWith('/'))
            return true;
        const auto *provider = BookProviders::builtIn().resolve({ key });
        if (provider && provider->preview)
            return key == word.sourceKey && !word.fingerprint.isEmpty();
        QFile file(key);
        if (!file.open(QIODevice::ReadOnly))
            return false;
        Publication publication;
        QString error;
        return publication.inspect(file, &error)
                && QString::fromLatin1(publication.fingerprint()) == word.fingerprint;
    };
    const auto *source = visibleBook(word.sourceKey);
    if (source && source->nativeId.isEmpty() && matches(word.sourceKey))
        return word.sourceKey;
    if (word.fingerprint.isEmpty())
        return {};
    for (const auto &book : index.books) {
        if (book.hidden || !inScope(book.key))
            continue;
        // Only Nickel can authorize access. Never inspect a catalogue book here.
        if (!book.nativeId.isEmpty()) {
            if (book.nativeId == word.identity)
                return book.key;
        } else if (book.key != word.sourceKey && book.key.startsWith('/') && !word.title.isEmpty()
                   && book.title.compare(word.title, Qt::CaseInsensitive) == 0
                   && matches(book.key)) {
            return book.key;
        }
    }
    return {};
}
} // namespace kobalt::library
