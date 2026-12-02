#include "standalone_entry.h"
#include "native_lifecycle.h"
#include "native_symbol.h"
#include "platform/api/reader_brand.h"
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
#include <QTouchEvent>
#include <QVBoxLayout>
#include <cstring>
#include <functional>
#include <new>

namespace kobalt {
// From reader_host_services.h, whose C++17 namespace Qt 5.2's moc cannot read.
namespace nickel {
ReaderBrand readerBrand();
}

namespace standalone {
void (*nativeMainNavView)(QWidget *, QWidget *) = nullptr;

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

// The six-bar mark of assets/kobalt.svg as an outline icon: thin bars on the
// canvas of Nickel's icons, so it lines up with the stock buttons.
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
    Q_OBJECT
public:
    EntryPanel() : QWidget(nullptr)
    {
        setObjectName("kobaltStandalonePanel");
        qApp->installEventFilter(this);
    }

    void build(const QString &nativeFamily)
    {
        if (layout())
            return;
        const auto fonts = systemFonts(nativeFamily);
        setAttribute(Qt::WA_StyledBackground);
        setStyleSheet("#kobaltStandalonePanel { background: white; }");
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(px(this, 96), 0, px(this, 96), 0);
        column->setSpacing(0);
        column->addStretch(3);
        // Kobalt's logo as on its About page, with the wordmark in Kobalt's
        // own serif. That font loads with Kobalt's interface fonts.
        if (interfaceFonts())
            interfaceFonts()();
        auto *mark = new QLabel(this);
        mark->setObjectName("kobaltStandaloneMark");
        mark->setAlignment(Qt::AlignCenter);
        mark->setPixmap(QPixmap::fromImage(logo(px(this, 160), QColor(0x16, 0x16, 0x16))));
        column->addWidget(mark);
        column->addSpacing(px(this, 80));
        auto *body = new QLabel(strings::get(nickel::readerBrand() == ReaderBrand::Tolino
                                                     ? "standalone.panel_body_tolino"
                                                     : "standalone.panel_body"),
                                this);
        body->setObjectName("kobaltStandaloneBody");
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
        auto *open = new QPushButton(strings::get("standalone.open"), this);
        open->setObjectName("kobaltStandaloneOpen");
        open->setFocusPolicy(Qt::NoFocus);
        applyFont(open, fonts.serif, 34, true);
        // As Nickel's grey buttons: dark with white text while pressed.
        open->setStyleSheet(QString("QPushButton { %1 background:#d9d9d9; border:none;"
                                    " padding:%2px %3px; }"
                                    " QPushButton:pressed { background:#262626; color:white; }")
                                    .arg(open->styleSheet())
                                    .arg(px(this, 18))
                                    .arg(px(this, 24)));
        new TouchClick(open);
        column->addWidget(open, 0, Qt::AlignHCenter);
        column->addStretch(4);
        connect(open, &QPushButton::clicked, this, [] {
            diagnostic("standalone-open-requested");
            if (openAction())
                openAction()();
        });
    }

    // Covers the content area between Nickel's status bar and its navigation bar.
    void showAbove(QWidget *navigation)
    {
        auto *window = navigation ? navigation->window() : nullptr;
        if (!window)
            return;
        // MainNavView joins the main window after its constructor, so the
        // panel finds its parent when it is first shown.
        if (parentWidget() != window)
            setParent(window);
        auto *label = navigation->findChild<QLabel *>("label");
        build(label ? label->font().family() : QString());
        auto *status = window->findChild<QWidget *>("StatusBarView");
        const int top = status && status->isVisible()
                ? status->mapTo(window, QPoint(0, status->height())).y()
                : 0;
        const int bottom = navigation->mapTo(window, QPoint()).y();
        setGeometry(0, top, window->width(), bottom - top);
        show();
        raise();
    }

protected:
    // The panel is a child of Nickel's main window, raised over its content.
    // Nickel's sleep and power-off view must cover it, with Kobalt's sleep
    // frame inside, so the panel steps aside while that view shows.
    bool eventFilter(QObject *object, QEvent *event) override
    {
        const auto type = event->type();
        if ((type != QEvent::Show && type != QEvent::Hide) || !object->isWidgetType()
            || !object->inherits("AbstractPowerView"))
            return false;
        auto *view = static_cast<QWidget *>(object);
        if (type == QEvent::Show && isVisible()) {
            if (view->parentWidget() == parentWidget())
                stackUnder(view);
            else {
                hiddenForPower = true;
                hide();
            }
        } else if (type == QEvent::Hide) {
            if (hiddenForPower) {
                hiddenForPower = false;
                show();
            }
            // Waking, Nickel marks its own current tab active again. Mark the
            // Kobalt tab after Nickel has finished, while the panel still shows.
            QPointer<EntryPanel> guard(this);
            qt::later(0, this, [guard] {
                if (guard && guard->isVisible())
                    guard->setTabActive(true);
            });
        }
        return false;
    }

public slots:

    void showFromTab()
    {
        diagnostic("standalone-tab-tapped");
        showAbove(navigation_);
        setTabActive(true);
    }

    void otherTabTapped()
    {
        hiddenForPower = false;
        hide();
        setTabActive(false);
    }

public:
    QPointer<QWidget> navigation_, tab_;
    QList<QPointer<QWidget>> others_;

private:
    bool hiddenForPower = false;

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

QPointer<EntryPanel> &panel()
{
    static QPointer<EntryPanel> value;
    return value;
}

QBoxLayout *layoutHolding(QWidget *root, QWidget *child)
{
    for (auto *layout : root->findChildren<QBoxLayout *>())
        if (layout->indexOf(child) >= 0)
            return layout;
    return nullptr;
}

void addNavigationTab(QWidget *view)
{
    const auto &api = navApi();
    if (!api.valid()) {
        diagnostic("standalone-tab-unavailable");
        return;
    }
    QList<QWidget *> buttons;
    for (auto *child : view->findChildren<QWidget *>())
        if (std::strcmp(child->metaObject()->className(), "MainNavButton") == 0)
            buttons.append(child);
    auto *more = view->findChild<QWidget *>("moreButton");
    auto *layout = more ? layoutHolding(view, more) : nullptr;
    if (!layout) {
        diagnostic("standalone-tab-no-layout", { { "buttons", buttons.size() } });
        return;
    }
    void *memory = ::operator new(NavApi::buttonAllocation);
    std::memset(memory, 0, NavApi::buttonAllocation);
    api.construct(memory, more->parentWidget());
    auto *tab = static_cast<QWidget *>(memory);
    tab->setObjectName("kobaltButton");
    api.setText(tab, strings::get("standalone.tab"));
    drawMark(tab, false);
    const int index = layout->indexOf(more);
    layout->insertWidget(index, tab, layout->stretch(index));
    tab->show();

    if (!panel())
        panel() = new EntryPanel();
    panel()->hide();
    panel()->navigation_ = view;
    panel()->tab_ = tab;
    panel()->others_.clear();
    for (auto *button : buttons) {
        panel()->others_.append(button);
        QObject::connect(button, SIGNAL(tapped()), panel(), SLOT(otherTabTapped()));
    }
    QObject::connect(tab, SIGNAL(tapped()), panel(), SLOT(showFromTab()));
    diagnostic("standalone-tab-added", { { "buttons", buttons.size() + 1 } });
}
} // namespace

const QString key = QStringLiteral("standalone_mode");
// The same file as nickel::selectionPath, which also holds the reader choice.
const QString configPath = QStringLiteral(KOBALT_CONFIG_DIR "/config.json");

bool enabled()
{
    static const bool value = saved();
    return value;
}

void addTab(QWidget *navigation)
{
    addNavigationTab(navigation);
}

void setInterfaceFonts(std::function<bool()> load)
{
    interfaceFonts() = std::move(load);
}

void setOpenAction(std::function<void()> action)
{
    openAction() = std::move(action);
}

bool saved()
{
    return storage::readJson(configPath).value(key).toBool(false);
}

bool save(bool on)
{
    auto config = storage::readJson(configPath);
    const bool previous = config.value(key).toBool(false);
    config[key] = on;
    if (!storage::writeJson(configPath, config))
        return false;
    diagnostic("setting-changed",
               qt::object({ { "setting", key }, { "previous", previous }, { "value", on } }),
               DiagnosticSeverity::Activity);
    return NativeLifecycle::restart(strings::get("native_ui.applying_standalone_mode"));
}
} // namespace standalone
} // namespace kobalt

extern "C" __attribute__((visibility("default"))) void kobalt_main_nav_view(QWidget *self,
                                                                            QWidget *parent)
{
    kobalt::standalone::nativeMainNavView(self, parent);
    if (kobalt::standalone::enabled())
        kobalt::standalone::addTab(self);
}

#include "standalone_entry.moc"
