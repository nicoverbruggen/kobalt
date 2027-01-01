#include "library_tab.h"
#include "native_symbol.h"
#include "nickel_page.h"
#ifndef Q_MOC_RUN
#  include "storage/record_writer.h"
#endif
#include "storage/reader_storage.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "kobalt_logo.h"
#include <QApplication>
#include <QBoxLayout>
#include <QEvent>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QTouchEvent>
#include <QVBoxLayout>
#include <cstring>
#include <functional>
#include <memory>
#include <new>

namespace kobalt {
namespace libraryTab {
SystemFonts systemFonts(const QString &nativeFamily)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const auto families = QFontDatabase::families();
#else
    const auto families = QFontDatabase().families();
#endif
    if (nativeFamily.compare(QLatin1String("Bariol"), Qt::CaseInsensitive) == 0)
        return { nativeFamily, nativeFamily };
    const auto pick = [&families](const char *modern, const char *legacy, const char *fallback) {
        if (families.contains(QLatin1String(modern), Qt::CaseInsensitive))
            return QString::fromLatin1(modern);
        if (families.contains(QLatin1String(legacy), Qt::CaseInsensitive))
            return QString::fromLatin1(legacy);
        return QString::fromLatin1(fallback);
    };
    return { pick("Rakuten Serif", "Georgia", "DefaultSerif"),
             pick("Rakuten Sans", "Avenir Next", "DefaultSansSerif") };
}

namespace {
struct NavApi
{
    // MainNavButton is 0x7c bytes on 4.38 and 0x68 on 6.0. The allocation
    // leaves room for later firmware; the native destructor frees it.
    static constexpr std::size_t buttonAllocation = 0x200;
    void (*construct)(void *,
                      QWidget *) = symbol<decltype(construct)>("_ZN13MainNavButtonC1EP7QWidget");
    void (*setText)(QWidget *, const QString &) =
            symbol<decltype(setText)>("_ZN13MainNavButton7setTextERK7QString");
    void (*setActive)(QWidget *,
                      bool) = symbol<decltype(setActive)>("_ZN13MainNavButton9setActiveEb");

    bool valid() const { return construct && setText && setActive; }
};

const NavApi &navApi()
{
    static const NavApi api;
    return api;
}

// Sizes are designed at 300 dpi. Nickel ships its navigation icons 42
// pixels high at that density, which is a steadier measure than the DPI that
// Qt reports: Qt 6 on firmware 6 reports a different value for the same panel.
int density(const QWidget *widget)
{
    static const int fromIcon = [] {
        const QPixmap icon(QStringLiteral(":/images/home/main_nav_more.png"));
        return icon.isNull() ? 0 : qRound(icon.height() * 300 / 42.0);
    }();
    if (fromIcon > 0)
        return fromIcon;
    return widget->physicalDpiY() > 0 ? widget->physicalDpiY() : 300;
}

int px(const QWidget *widget, int value)
{
    return qMax(1, qRound(value * density(widget) / 300.0));
}

// A stylesheet keeps Nickel's application stylesheet from replacing the font.
void applyFont(QWidget *widget, const QString &family, int pixels, bool italic = false)
{
    QFont font(family);
    font.setPixelSize(px(widget, pixels));
    font.setItalic(italic);
    widget->setFont(font);
    auto escaped = family;
    escaped.replace('\\', QLatin1String("\\\\")).replace('"', QLatin1String("\\\""));
    widget->setStyleSheet(QString("font-family:\"%1\";font-size:%2px;font-style:%3;"
                                  "font-weight:400;color:black;")
                                  .arg(escaped)
                                  .arg(font.pixelSize())
                                  .arg(italic ? "italic" : "normal"));
}

// The ink of one of Nickel's navigation icons: black, or red when active on
// colour screens. Sampling the stock image follows the device's own theme.
QColor iconInk(const char *resource, const QColor &fallback)
{
    const QImage image(QString::fromLatin1(resource));
    QColor best = fallback;
    int bestScore = -1;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x) {
            // pixelColor arrived in Qt 5.6; firmware 4 has Qt 5.2.
            const QColor colour = QColor::fromRgba(image.pixel(x, y));
            if (colour.alpha() < 200)
                continue;
            // Darkest, then most saturated, pixel: the stroke, not its antialiasing.
            const int score = (255 - colour.value()) + colour.saturation();
            if (score > bestScore) {
                bestScore = score;
                best = colour;
                best.setAlpha(255);
            }
        }
    return best;
}

// The width that wraps `text` into as few lines as `maximum` does, with the
// lines as even as possible, so the last line is not a single word.
int balancedWidth(const QString &text, const QFont &font, int maximum)
{
    const QFontMetrics metrics(font);
    const auto height = [&](int width) {
        return metrics.boundingRect(QRect(0, 0, width, 0), Qt::TextWordWrap, text).height();
    };
    const int lines = height(maximum);
    int low = maximum / 2, high = maximum;
    while (low < high) {
        const int middle = (low + high) / 2;
        if (height(middle) > lines)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}

// The six-bar mark of assets/logos/kobalt-symbol.svg as an outline icon: thin bars on the
// canvas of Nickel's icons, so it lines up with the stock buttons.
QPixmap markIcon(const QWidget *widget, bool active)
{
    const QPixmap reference(QStringLiteral(":/images/home/main_nav_more.png"));
    const QSize canvas =
            reference.isNull() ? QSize(px(widget, 42), px(widget, 42)) : reference.size();
    QPixmap pixmap(canvas);
    pixmap.fill(Qt::transparent);
    const QColor ink = active ? iconInk(":/images/home/main_nav_more_active.png", Qt::black)
                              : iconInk(":/images/home/main_nav_more.png", Qt::black);
    QPainter painter(&pixmap);
    // Thin bars, as the outlines of Nickel's own icons, filling 0.86 of the canvas.
    const int inner = qRound(canvas.height() * 0.86);
    drawBars(painter, QRect(0, (canvas.height() - inner) / 2, canvas.width(), inner),
             qMax(2, canvas.height() / 14), ink);
    return pixmap;
}

// setPixmap takes a resource path, so draw the mark into the icon label.
void drawMark(QWidget *tab, bool active)
{
    if (auto *icon = tab->findChild<QLabel *>("pixmap"))
        icon->setPixmap(markIcon(tab, active));
}

// Qt 5.2 on firmware 4 delivers taps as touch events and does not turn them
// into clicks for widgets outside Nickel's own classes. Click on release.
class TouchClick final : public QObject
{
public:
    explicit TouchClick(QAbstractButton *button) : QObject(button), button_(button)
    {
        button->setAttribute(Qt::WA_AcceptTouchEvents);
        button->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched != button_)
            return false;
        const auto inside = [this, event] {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
            const auto points = static_cast<QTouchEvent *>(event)->points();
            return !points.isEmpty()
                    && button_->rect().contains(points.first().position().toPoint());
#else
            const auto points = static_cast<QTouchEvent *>(event)->touchPoints();
            return !points.isEmpty() && button_->rect().contains(points.first().pos().toPoint());
#endif
        };
        switch (event->type()) {
        case QEvent::TouchBegin:
            pressed_ = true;
            button_->setDown(true);
            event->accept();
            return true;
        case QEvent::TouchUpdate:
            button_->setDown(inside());
            return true;
        case QEvent::TouchEnd: {
            const bool click = pressed_ && inside();
            pressed_ = false;
            button_->setDown(false);
            if (click)
                button_->click();
            return true;
        }
        case QEvent::TouchCancel:
            pressed_ = false;
            button_->setDown(false);
            return true;
        default:
            return false;
        }
    }

private:
    QAbstractButton *button_;
    bool pressed_ = false;
};

std::function<bool()> &interfaceFonts()
{
    static std::function<bool()> load;
    return load;
}

std::function<void()> &openAction()
{
    static std::function<void()> action;
    return action;
}

// Laid out like Nickel's empty My Books screen: Kobalt's logo, serif text and
// a grey button with an italic serif label.
class EntryPanel final : public QWidget
{
public:
    explicit EntryPanel(const QString &nativeFamily) : QWidget(nullptr)
    {
        setObjectName("kobaltLibraryTabPanel");
        build(nativeFamily);
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        clearStatusBar();
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        clearStatusBar();
    }

private:
    QVBoxLayout *column = nullptr;

    // Nickel's status bar lies over the top of the page. Centre the content
    // in the part of the page below it.
    void clearStatusBar()
    {
        int top = 0;
        auto *host = window();
        for (const auto *bar : host->findChildren<QWidget *>())
            if (bar->inherits("StatusBarView") && bar->isVisible()) {
                // mapTo() needs an ancestor, so map through the shared window.
                const QRect area(mapFrom(host, bar->mapTo(host, QPoint())), bar->size());
                if (area.intersects(rect()))
                    top = qMax(top, area.bottom() + 1);
            }
        const auto margins = column->contentsMargins();
        if (margins.top() != top)
            column->setContentsMargins(margins.left(), top, margins.right(), margins.bottom());
    }

    void build(const QString &nativeFamily)
    {
        if (layout())
            return;
        const auto fonts = systemFonts(nativeFamily);
        setAttribute(Qt::WA_StyledBackground);
        setStyleSheet("#kobaltLibraryTabPanel { background: white; }");
        column = new QVBoxLayout(this);
        column->setContentsMargins(px(this, 96), 0, px(this, 96), 0);
        column->setSpacing(0);
        // The content is centred as one group.
        column->addStretch(1);
        // Kobalt's logo, with the wordmark in Kobalt's own serif and as far
        // below the mark as on its loading screen. That font loads with
        // Kobalt's interface fonts.
        if (interfaceFonts())
            interfaceFonts()();
        auto *mark = new QLabel(this);
        mark->setObjectName("kobaltLibraryTabMark");
        mark->setAlignment(Qt::AlignCenter);
        mark->setPixmap(QPixmap::fromImage(
                logo(px(this, 160), QColor(0x16, 0x16, 0x16), LogoSpacing::Loading)));
        column->addWidget(mark);
        // The logo stands apart from the text, as a title above it.
        column->addSpacing(px(this, 128));
        auto *body = new QLabel(strings::get("library_tab.panel_body"), this);
        body->setObjectName("kobaltLibraryTabBody");
        body->setAlignment(Qt::AlignCenter);
        body->setWordWrap(true);
        applyFont(body, fonts.serif, 32);
        // Narrower than the panel, with even lines. Measure with the font the
        // stylesheet gives it: Tolino's Bariol has taller lines than Kobo's serif.
        body->ensurePolished();
        const int bodyWidth = balancedWidth(body->text(), body->font(), px(this, 720));
        const int bodyHeight =
                QFontMetrics(body->font())
                        .boundingRect(QRect(0, 0, bodyWidth, 0), Qt::TextWordWrap, body->text())
                        .height();
        body->setFixedSize(bodyWidth + 2, bodyHeight + px(this, 4));
        column->addWidget(body, 0, Qt::AlignHCenter);
        column->addSpacing(px(this, 64));
        auto *open = actionButton(this, strings::get("library_tab.open"), fonts.serif);
        open->setObjectName("kobaltLibraryTabOpen");
        column->addWidget(open, 0, Qt::AlignHCenter);
        column->addStretch(1);
        connect(open, &QPushButton::clicked, this, [] {
            diagnostic("library-open-requested");
            if (openAction())
                openAction()();
        });
    }
};

// The Kobalt tab: shows the panel as a page of Nickel's view stack, with
// Nickel's bars, and keeps the tab marks. Nickel keeps the page in its
// history: its own views, such as Search, return to it. Another tab, or a
// USB connect, removes it.
class TabController final : public QObject
{
    Q_OBJECT
public:
    TabController() : QObject(qApp) { qApp->installEventFilter(this); }

    void inspect(QWidget *view);

    bool requested() const { return wanted; }

    bool registered() const { return wanted && tab_ && !tab_->isHidden(); }

    bool hasPanel() const { return bool(page); }

    void setRequested(bool on)
    {
        wanted = on;
        if (tab_)
            tab_->setVisible(on);
        if (!on) {
            // A reader may still cover the panel. Keep its page stack intact
            // until the panel next appears, then return to the previous tab.
            if (page && page->shown())
                markTabLater();
            return;
        }
        for (auto *view : QApplication::allWidgets())
            if (view->isVisible())
                inspect(view);
    }

public slots:

    void showFromTab()
    {
        if (!registered() || sender() != tab_)
            return;
        diagnostic("library-tab-tapped");
        if (!page || !page->shown()) {
            // A view of Nickel's own covers an earlier panel. Replace it.
            page.reset();
            auto *label = navigation_ ? navigation_->findChild<QLabel *>("label") : nullptr;
            auto *panel = new EntryPanel(label ? label->font().family() : QString());
            QPointer<TabController> guard(this);
            nickel::NickelPage::Events events;
            events.appearing = [guard] {
                if (guard)
                    guard->markTabLater();
            };
            // The panel has left the page. It is made again for the next tap.
            events.leaving = [guard, shown = QPointer<QWidget>(panel)] {
                if (shown)
                    shown->deleteLater();
                if (guard)
                    guard->page.reset();
            };
            page = std::make_unique<nickel::NickelPage>();
            if (!page->push(panel, std::move(events), nickel::NickelPage::Bars::Kept)) {
                page.reset();
                delete panel;
                return;
            }
            diagnostic("library-panel-pushed");
        }
        setTabActive(true);
    }

    // Runs after Nickel's own handler for the tab. Nickel pops the current
    // page when it shows a tab's view; if the panel remains, as when Nickel's
    // page under it was already that tab's, remove it here.
    void otherTabTapped()
    {
        if (!wanted)
            return;
        setTabActive(false);
        QPointer<QWidget> tapped = qobject_cast<QWidget *>(sender());
        QPointer<TabController> guard(this);
        qt::later(0, this, [guard, tapped] {
            if (!guard || !guard->page || !guard->page->shown())
                return;
            guard->page.reset();
            // Nickel did not handle the tap, so it does not mark its tab.
            guard->setTabActive(false);
            if (tapped)
                navApi().setActive(tapped, true);
        });
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (wanted && event->type() == QEvent::Show && object->isWidgetType())
            inspect(static_cast<QWidget *>(object));
        // Nickel marks its current tab after wake. Restore the Kobalt mark
        // while the panel shows.
        if (page && event->type() == QEvent::Hide && object->isWidgetType()
            && object->inherits("AbstractPowerView"))
            markTabLater();
        return false;
    }

private:
    void addNavigationTab(QWidget *view);

    QPointer<QWidget> navigation_, tab_;
    bool wanted = false;
    QList<QPointer<QWidget>> others_;
    std::unique_ptr<nickel::NickelPage> page;

    // Nickel clears its tab marks when it shows the page.
    void markTabLater()
    {
        QPointer<TabController> guard(this);
        qt::later(0, this, [guard] {
            if (!guard || !guard->page || !guard->page->shown())
                return;
            if (guard->wanted)
                guard->setTabActive(true);
            else
                guard->page.reset();
        });
    }

    void setTabActive(bool active)
    {
        const auto &api = navApi();
        if (tab_) {
            api.setActive(tab_, active);
            // setActive loads the button's own pixmap paths, which the tab lacks.
            drawMark(tab_, active);
        }
        if (active)
            for (const auto &other : others_)
                if (other)
                    api.setActive(other, false);
    }
};

QPointer<TabController> &tabController()
{
    static QPointer<TabController> value;
    return value;
}

QBoxLayout *layoutHolding(QWidget *root, QWidget *child)
{
    for (auto *layout : root->findChildren<QBoxLayout *>())
        if (layout->indexOf(child) >= 0)
            return layout;
    return nullptr;
}

void TabController::inspect(QWidget *view)
{
    if (!view->inherits("MainNavView") || (navigation_ == view && tab_))
        return;
    // NickelMenu changes stock tabs by layout index in the constructor.
    // Wait until it and Nickel have both finished setting up the bar.
    qt::later(0, this, [this, guard = QPointer<QWidget>(view)] {
        if (wanted && guard && guard->isVisible() && (navigation_ != guard || !tab_)
            && nickel::NickelPage::available())
            addNavigationTab(guard);
    });
}

void TabController::addNavigationTab(QWidget *view)
{
    const auto &api = navApi();
    auto *more = view->findChild<QWidget *>("moreButton");
    auto *layout = more ? layoutHolding(view, more) : nullptr;
    if (!layout) {
        diagnostic("library-tab-no-layout");
        return;
    }
    QList<QWidget *> buttons;
    for (int i = 0; i < layout->count(); ++i) {
        auto *button = layout->itemAt(i)->widget();
        // NickelMenu's button opens a popup over the current page.
        if (button && button->inherits("MainNavButton") && button->objectName() != "nmButton")
            buttons.append(button);
    }
    void *memory = ::operator new(NavApi::buttonAllocation);
    std::memset(memory, 0, NavApi::buttonAllocation);
    api.construct(memory, more->parentWidget());
    auto *tab = static_cast<QWidget *>(memory);
    tab->setObjectName("kobaltButton");
    api.setText(tab, strings::get("library_tab.tab"));
    drawMark(tab, false);
    if (!connect(tab, SIGNAL(tapped()), this, SLOT(showFromTab()))) {
        delete tab;
        diagnostic("library-tab-unavailable");
        return;
    }

    navigation_ = view;
    tab_ = tab;
    others_.clear();
    for (auto *button : buttons) {
        others_.append(button);
        connect(button, SIGNAL(tapped()), this, SLOT(otherTabTapped()), Qt::UniqueConnection);
    }
    const int index = layout->indexOf(more);
    layout->insertWidget(index, tab, layout->stretch(index));
    tab->show();
    diagnostic("library-tab-added", { { "buttons", layout->count() } });
}
} // namespace

// Keep the original key so an existing tab remains visible after an update.
const QString key = QStringLiteral("standalone_mode");
// The same file as nickel::selectionPath, which also holds the reader choice.
const QString configPath = QStringLiteral(KOBALT_CONFIG_DIR "/config.json");

QPushButton *actionButton(QWidget *parent, const QString &text, const QString &family)
{
    auto *button = new QPushButton(text, parent);
    button->setFocusPolicy(Qt::NoFocus);
    applyFont(button, family, 34, true);
    // As Nickel's grey buttons: dark with white text while pressed.
    button->setStyleSheet(QString("QPushButton { %1 background:#d9d9d9; border:none;"
                                  " padding:%2px %3px; }"
                                  " QPushButton:pressed { background:#262626; color:white; }"
                                  " QPushButton:disabled { color:#8c8c8c; }")
                                  .arg(button->styleSheet())
                                  .arg(px(parent, 18))
                                  .arg(px(parent, 24)));
    new TouchClick(button);
    return button;
}

bool supported()
{
    return nickel::NickelPage::supported() && navApi().valid();
}

bool requested()
{
    return tabController() && tabController()->requested();
}

bool enabled()
{
    const auto &controller = tabController();
    return controller && controller->registered();
}

bool allowsLocalLookup()
{
    const auto &controller = tabController();
    return controller && (controller->registered() || controller->hasPanel());
}

void setInterfaceFonts(std::function<bool()> load)
{
    interfaceFonts() = std::move(load);
}

void watchNavigation(bool requested, std::function<void()> openLibrary)
{
    if (!supported())
        return;
    openAction() = std::move(openLibrary);
    auto &controller = tabController();
    if (!controller)
        controller = new TabController();
    controller->setRequested(requested);
}

bool saved()
{
    return storage::readJson(configPath).value(key).toBool(false);
}

namespace {
struct Written
{
    bool saved = false;
    bool previous = false;
};

// Writes the choice and reports the one it replaced.
Written write(bool on, const QString &path = configPath)
{
    const auto read = storage::readJsonFile(path);
    if (read.status != storage::ReadStatus::Ok && read.status != storage::ReadStatus::Missing)
        return {};
    auto config = read.object;
    if (read.status == storage::ReadStatus::Missing)
        config["enabled"] = true;
    Written result;
    result.previous = config.value(key).toBool(false);
    config[key] = on;
    result.saved = storage::writeJson(path, config);
    return result;
}

// Both integration switches edit config.json. Queue the whole read and write
// on the same thread as the automatic opening preference.
void inBackground(std::function<void()> work)
{
    static storage::RecordWriter writer(storage::RecordWriter::Delivery::All);
    writer.post(
            [work = std::move(work)] {
                work();
                return true;
            },
            {});
}
} // namespace

void saveInBackground(bool on, std::function<void(bool)> done)
{
    saveInBackgroundAt(configPath, on, std::move(done));
}

void saveInBackgroundAt(const QString &path, bool on, std::function<void(bool)> done)
{
    inBackground([path, on, done] {
        const auto written = write(on, path);
        qt::invoke(
                qApp,
                [on, written, done] {
                    if (written.saved) {
                        if (tabController())
                            tabController()->setRequested(on);
                        diagnostic("setting-changed",
                                   qt::object({ { "setting", key },
                                                { "previous", written.previous },
                                                { "value", on } }),
                                   DiagnosticSeverity::Activity);
                    }
                    done(written.saved);
                },
                Qt::QueuedConnection);
    });
}
} // namespace libraryTab
} // namespace kobalt

#include "library_tab.moc"
