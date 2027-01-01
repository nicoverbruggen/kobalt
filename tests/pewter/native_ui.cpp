#include "nickel.h"
#include "ui/style/widget_theme.h"
#include "dictionary.h"
#include "app/about/about_page.h"
#include "app/about/update_settings_modal.h"
#include <QCheckBox>
#include <QPushButton>
#include "hosts/kobo/common/native_light.h"
#include "hosts/kobo/common/native_fallback.h"
#include "support/strings.h"
#include "hosts/kobo/common/native_ui.h"
#include "hosts/kobo/common/browser_handoff.h"
#include "hosts/kobo/common/reader_host_services.h"
#include "hosts/kobo/common/reading_cpus.h"
#include "platform/api/display_refresh.h"
#include "platform/api/reader_refresh.h"
#include "hosts/kobo/display/page_animation.h"
#include "hosts/kobo/display/refresh_overrides.h"
#include "hosts/kobo/display/reader_screen.h"
#include "hosts/kobo/display/sleep_refresh.h"
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#  include "hosts/kobo/nickel-qt5/browser_layout.h"
#  include "hosts/kobo/nickel-qt5/refresh.h"
#else
#  include "hosts/kobo/nickel-qt6/refresh.h"
#  include <QMouseEvent>
#endif
#include <QApplication>
#include <QBackingStore>
#include <QDialog>
#include <QMainWindow>
#include <QMessageBox>
#include <QElapsedTimer>
#include <QPaintEvent>
#include <QStackedLayout>
#include <QPainter>
#include <QWidget>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>

extern "C" void nh_log(const char *, ...) { }

struct ConfirmationDialogFactory
{
    static QDialog *showErrorDialog(const QString &title, const QString &message);
};

static QDialog *errorDialog;
static int errorsShown;
static QString errorTitle, errorMessage;

QDialog *ConfirmationDialogFactory::showErrorDialog(const QString &title, const QString &message)
{
    ++errorsShown;
    errorTitle = title;
    errorMessage = message;
    if (errorDialog)
        errorDialog->show();
    return errorDialog;
}

// A successful trial may return to a book only from an unobstructed Nickel landing page.
static void checkUpdateReturn()
{
    using kobalt::nickel::canReturnToBook;
    QMainWindow window;

    struct View final : QWidget
    {
        using QWidget::QWidget;
        const char *name = "HomePageView";

        void *qt_metacast(const char *type) override
        {
            return std::strcmp(type, name) == 0 ? this : QWidget::qt_metacast(type);
        }
    } page(&window), pin(&window);

    pin.name = "PinCodeInputDialog";
    pin.hide();
    window.show();
    require(canReturnToBook(), "Home blocked an update return");
    pin.show();
    require(!canReturnToBook(), "A return could cover the PIN screen");
    pin.hide();
    page.name = "GridLibraryView";
    require(canReturnToBook(), "My Books blocked an update return");
    // On firmware 4 the grid can sit directly inside DragonLibraryView.
    page.name = "DragonLibraryView";
    require(canReturnToBook(), "My Books without GridLibraryView blocked an update return");
    page.hide();
    require(!canReturnToBook(), "Hidden My Books allowed an update return");
    page.show();
    pin.show();
    require(!canReturnToBook(), "A return from My Books could cover the PIN screen");
    pin.hide();
    QDialog other(&window);
    other.setWindowFlags(Qt::Widget);
    other.show();
    require(!canReturnToBook(), "A return could cover a child dialog");
    other.hide();
    page.name = "ReadingView";
    require(!canReturnToBook(), "A return could interrupt the built-in reader");
}

// Wait for Nickel, respect its child dialogs, cancel on recovery and show only once.
static void checkErrorAlert()
{
    QMainWindow window;
    QDialog other(&window), error(&window);
    other.setWindowFlags(Qt::Widget);
    error.setWindowFlags(Qt::Widget);
    error.hide();
    errorDialog = &error;
    const auto message = kobalt::strings::get("native_ui.startup_message");
    kobalt::NativeErrorAlert alert;
    alert.request(message);
    QApplication::processEvents();
    require(errorsShown == 0, "no startup dialog before Nickel shows its window");
    window.show();
    other.show();
    QApplication::processEvents();
    require(errorsShown == 0, "startup dialog covered a Nickel dialog");
    other.hide();
    alert.cancel();
    kobalt::nickel::reportDeferredStartup("portrait-screen");
    QApplication::processEvents();
    require(errorsShown == 0, "recovery or a screen wait left a queued error");
    other.show();
    alert.request(message);
    QApplication::processEvents();
    other.hide();
    QApplication::processEvents();
    require(errorsShown == 1 && error.isVisible(), "missing native error after Nickel was ready");
    requireSame(errorTitle, kobalt::strings::get("native_ui.missing_assets_title"), "error title");
    requireSame(errorMessage, message, "startup instructions");
    error.hide();
    alert.request(message);
    QApplication::processEvents();
    require(errorsShown == 1 && !error.isVisible(), "startup retries repeated the alert");

    errorDialog = nullptr;
    kobalt::NativeErrorAlert fallback;
    fallback.request(message);
    QApplication::processEvents();
    auto *box = window.findChild<QMessageBox *>();
    require(box && box->isVisible() && box->isModal(), "missing Qt fallback for failed factory");
    requireSame(box->text(), message, "fallback instructions");
    box->accept();
}

extern "C" void *nh_dlhook(void *, const char *, void *)
{
    require(false, "native UI test attempted to install a loader hook");
    return nullptr;
}

// These stand-ins put the exported level method in a firmware-specific slot.
struct HardwareInterface
{
    void **vtable = nullptr;
    int percent = 0, state = 0;
    bool isCharging();
};

bool HardwareInterface::isCharging()
{
    return state != 0;
}

struct MTK : HardwareInterface
{
    int getBatteryLevel() const;
    int chargingState();
};

int MTK::getBatteryLevel() const
{
    return percent;
}

int MTK::chargingState()
{
    return state;
}

struct iMX508 : HardwareInterface
{
    int getBatteryLevel() const; // This model exercises the missing chargingState fallback.
};

int iMX508::getBatteryLevel() const
{
    return percent;
}

static HardwareInterface *currentHardware;

struct HardwareFactory
{
    static HardwareInterface *sharedInstance();
};

HardwareInterface *HardwareFactory::sharedInstance()
{
    return currentHardware;
}

static bool hideCpuEvent;
static int batteryLookups;
extern "C" void *__real_dlsym(void *, const char *);

extern "C" void *__wrap_dlsym(void *handle, const char *name)
{
    if (hideCpuEvent && std::strstr(name, "CPUAllocationEvent"))
        return nullptr;
    if (std::strstr(name, "getBatteryLevel") || std::strstr(name, "chargingState"))
        ++batteryLookups;
    return __real_dlsym(handle, name);
}

static const auto cpuEventType = QEvent::Type(QEvent::registerEventType());

enum CPUFreqGovernor { ReaderGovernor = 3 };

struct CPUAllocationEvent : QEvent
{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    CPUAllocationEvent(const QString &, int);
#else
    CPUAllocationEvent(const QString &, int, CPUFreqGovernor, bool);
#endif
    QString context;
    int cores;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    CPUFreqGovernor governor;
    bool disableIdle;
#endif
};

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
static_assert(sizeof(CPUAllocationEvent) == 0x14);

CPUAllocationEvent::CPUAllocationEvent(const QString &name, int count)
    : QEvent(cpuEventType), context(name), cores(count)
{
}
#else
static_assert(sizeof(CPUAllocationEvent) == 0x24);

CPUAllocationEvent::CPUAllocationEvent(const QString &name, int count, CPUFreqGovernor policy,
                                       bool disable)
    : QEvent(cpuEventType), context(name), cores(count), governor(policy), disableIdle(disable)
{
}
#endif

// Match the native reading policy and release only accepted requests.
static void checkReadingCpus()
{
    struct Receiver : QObject
    {
        QList<int> requests;

        bool eventFilter(QObject *target, QEvent *event) override
        {
            if (event->type() != cpuEventType)
                return false;
            auto *cpu = static_cast<CPUAllocationEvent *>(event);
            require(target == qApp, "Nickel receives CPU requests on the application");
            require(cpu->context == QStringLiteral("KobaltReader"), "private CPU context");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
            require(cpu->governor == ReaderGovernor && !cpu->disableIdle,
                    "keep Nickel's reading governor and idle policy");
#endif
            requests.append(cpu->cores);
            return true;
        }
    } receiver;

    qApp->installEventFilter(&receiver);
    {
        kobalt::nickel::ReadingCpus cpus;
        hideCpuEvent = true;
        cpus.acquire();
        hideCpuEvent = false;
        cpus.release();
        pewter::options().stylusEnabled = false;
        cpus.acquire();
        cpus.acquire();
        cpus.release();
        cpus.release();
        pewter::options().stylusEnabled = true;
        cpus.acquire();
        pewter::options().stylusEnabled = false;
        require(receiver.requests.isEmpty(), "CPU requests must be asynchronous");
    }
    QCoreApplication::sendPostedEvents(qApp, cpuEventType);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    const QList<int> expected{ 1, -1, 3, -1 };
#else
    const QList<int> expected{ 3, -1, 3, -1 };
#endif
    require(receiver.requests == expected, "balance each request through close or destruction");
}

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
// Exercise the browser references with synthetic Thumb calls and no Nickel code.
static void checkBrowserLayout()
{
    auto signature = kobalt::nickel_qt5::browserConstructor();
    alignas(4) unsigned char image[128]{};
    const auto start = reinterpret_cast<uintptr_t>(image);
    nfx::ModuleMemory memory;
    memory.ranges.push_back({ start, start + sizeof(image), nfx::Read | nfx::Execute });
    memory.got = start + 80;
    auto put = [&](size_t offset, uint32_t word) {
        std::memcpy(image + offset, &word, sizeof(word));
    };
    // Keep the real reference positions and names. Hash a synthetic field store
    // with blank references so this fixture can move each target independently.
    put(38, 0x7308); // strb r0, [r1, #12]
    const QByteArray body(reinterpret_cast<const char *>(image), 68);
    const auto digest = QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex();
    signature.sha256 = digest.constData();
    auto matches = [&](unsigned shift) {
        const auto resolve = [&](const char *name) -> uintptr_t {
            if (!std::strcmp(name, "_ZN7QObjectC2EPS_"))
                return start + 13 + shift;
            if (!std::strcmp(name, "_ZN4QUrlC1Ev"))
                return start + 31 + shift;
            if (!std::strcmp(name, "_ZN7QObjectD2Ev"))
                return start + 51 + shift;
            if (!std::strcmp(name, "__cxa_end_cleanup"))
                return start + 55 + shift;
            if (!std::strcmp(name, "_ZTV22BrowserWorkflowManager"))
                return start + 112;
            if (!std::strcmp(name, "_ZN10QArrayData11shared_nullE"))
                return start + 116;
            return 0;
        };
        return nfx::matchesCode(memory, start, signature, resolve);
    };
    for (unsigned shift : { 0u, 8u }) {
        for (auto offset : { 8, 26, 46, 50 })
            put(offset, 0xf800f000u + (shift << 15)); // Thumb BL to PC + shift
        put(56, 80 - 18);
        put(60, shift);
        put(64, shift + 4);
        put(80 + shift, start + 112);
        put(84 + shift, start + 116);
        require(matches(shift), "Relinking the browser changed its detected layout");
    }
    require(!matches(0), "Browser accepted a different callee");
    put(38, 0x7348); // strb r0, [r1, #13]
    require(!matches(8), "Browser ignored a changed field offset");
    put(38, 0x7308);
    // The earlier pair of slots still resolves both symbols with this wrong base.
    put(56, 72 - 18);
    require(!matches(8), "Browser accepted the wrong global offset table");
    put(56, 80 - 18);
    put(88, start + 116);
    require(!matches(8), "Browser accepted the wrong vtable");
    require(!kobalt::nativeReaderBrowserAvailable(), "Pewter has no browser manager");
}
#endif

static void checkBattery()
{
    auto check = [](int percent, bool charging, bool full) {
        const auto status = kobalt::nativeReaderBattery();
        require(status.percent == percent && status.charging == charging
                        && status.fullyCharged == full,
                "native battery must read the current device and charge state");
    };
    check(-1, false, false);
    MTK mtk;
    iMX508 imx;
    void *mtkTable[0xa0 / sizeof(void *) + 1]{}, *imxTable[0xa0 / sizeof(void *) + 1]{};
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    const int mtkSlot = 0x84, imxSlot = 0x90;
#else
    const int mtkSlot = 0x9c, imxSlot = 0xa0;
#endif
    auto setLevel = [](void **table, int offset, const char *name) {
        table[offset / sizeof(void *)] = __real_dlsym(RTLD_DEFAULT, name);
        require(table[offset / sizeof(void *)], "Pewter battery implementation must be exported");
    };
    setLevel(mtkTable, mtkSlot, "_ZNK3MTK15getBatteryLevelEv");
    setLevel(imxTable, imxSlot, "_ZNK6iMX50815getBatteryLevelEv");
    mtk.vtable = mtkTable;
    currentHardware = &mtk;
    mtk.percent = 34;
    check(34, false, false);
    const auto firstLookups = batteryLookups;
    require(firstLookups > 0, "first battery reading must look up a hardware implementation");
    mtk.percent = 100;
    mtk.state = 2;
    check(100, true, true);
    currentHardware = &imx;
    imx.vtable = imxTable;
    imx.percent = 86;
    imx.state = 1;
    check(86, true, false);
    imx.percent = 101;
    check(-1, true, false);
    imxTable[imxSlot / sizeof(void *)] =
            __real_dlsym(RTLD_DEFAULT, "_ZN17HardwareInterface10isChargingEv");
    check(-1, false, false);
    currentHardware = nullptr;
    check(-1, false, false);
    require(batteryLookups == firstLookups,
            "repeated battery readings resolved hardware symbols again");
}

namespace {
using namespace kobalt::platform;
QRegion submitted;
quint64 submittedFlags;
int submittedCount = 0;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
bool lookupDuringFlush = true;
#endif

template <typename Flags>
void captureSingleFlush(QBackingStore *, const QRegion &region, QWindow *, const QPoint &,
                        const Flags &flags)
{
    require(flags.size() == 1, "Expected one native update policy");
    ++submittedCount;
    submitted = region;
    submittedFlags = flags.first().second;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (lookupDuringFlush)
        lookupReaderRefreshFlags(nullptr, submittedFlags, region.boundingRect());
#endif
}

void checkSleepRefresh()
{
    QWidget home, unrelated;
    unrelated.show();
    home.resize(300, 400);
    QWidget frame(&home);
    frame.setGeometry(home.rect());
    home.show();
    QApplication::processEvents();
    QBackingStore native(home.windowHandle()), other(unrelated.windowHandle());
    native.resize(home.size());
    other.resize(unrelated.size());
    nativeFlush = captureSingleFlush<FlushFlags>;
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    nativeFlush32 = captureSingleFlush<FlushFlags32>;
    const int firstAttribute = 128;
    const int abis = 2;
#else
    // The compositor finds Nickel's old partial policy even when flush carries
    // different flags. The matching lookup must retain the requested cleanup.
    nativeRefreshFlags = [](void *, quint64 &flags, const QRect &) { flags = 4; };
    const int firstAttribute = Qt::WA_KoboEpdFlagsStart;
    const int abis = 1;
#endif
    const quint64 clean = (quint64(1) << (Qt::WA_KoboEpdWfModeGC16 - firstAttribute))
            | (quint64(1) << (Qt::WA_KoboEpdUpdateModeFull - firstAttribute));
    const auto rotated = sleepFrameTransform(home.size().transposed(), home.size(), 90);
    const QRect status = rotated.mapRect(QRect(180, 260, 24, 12));
    require(status == QRect(28, 180, 12, 24), "Charging damage missed the rotated battery");
    // Power updates can reach the driver after the reader has disappeared.
    QImage sleepCanvas(16, 16, QImage::Format_RGB32);
    QPainter sleepPainter(&sleepCanvas);
    prepareImagePaint(&frame, sleepPainter, ImageSurface::SleepFrame);
    require(ownsDisplayUpdate(), "Visible sleep frame lost display corrections");
    frame.hide();
    require(!ownsDisplayUpdate(), "Hidden sleep frame retained display corrections");
    frame.show();
    SleepRefresh request;
    for (int abi = 0; abi < abis; ++abi) {
        auto send = [&](QBackingStore &store) {
            submitted = {};
            submittedFlags = 0;
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
            if (abi == 1)
                flushReader32(&store, status, store.window(), {}, { { status, 4 } });
            else
#endif
                flushReader(&store, status, store.window(), {}, { { status, 4 } });
        };
        request.begin(true);
        send(native);
        require(submittedFlags == 4, "Unpainted sleep frame consumed the flash");
        request.painted(&frame);
        send(other);
        require(submittedFlags == 4, "Unrelated window consumed the sleep flash");
        send(native);
        require(submittedFlags == clean && submitted == QRegion(home.rect()),
                "First power-frame flush did not clear the whole screen with full GC16");
        request.painted(&frame);
        send(native);
        require(submittedFlags == 4 && submitted == QRegion(status),
                "Status update repeated the sleep flash");
        request.begin(false);
        request.painted(&frame);
        send(native);
        require(submittedFlags == 4, "Clean text requested a flash");
        request.begin(true);
        request.painted(&frame);
        request.reset();
        send(native);
        require(submittedFlags == 4, "Wake left a pending sleep flash");
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    lookupDuringFlush = false;
    request.begin(true);
    request.painted(&frame);
    flushReader(&native, status, native.window(), {}, { { status, 4 } });
    require(submitted == QRegion(home.rect()) && submittedFlags == clean,
            "Deferred MTK lookup had no full-frame submission");
    flushReader(&native, status, native.window(), {}, { { status, 4 } });
    require(submitted == QRegion(status) && submittedFlags == 4,
            "Second backing-store flush resubmitted the full screen");
    quint64 flags = 0;
    lookupReaderRefreshFlags(nullptr, flags, home.rect());
    require(flags == clean, "Delayed MTK lookup replaced GC16 with Nickel's stale policy");
    lookupReaderRefreshFlags(nullptr, flags, home.rect());
    require(flags == 4, "Delayed MTK lookup repeated the cleanup");
    request.begin(true);
    request.painted(&frame);
    lookupReaderRefreshFlags(nullptr, flags, status);
    require(flags == 4, "An unrelated compositor rectangle consumed the sleep flash");
    lookupReaderRefreshFlags(nullptr, flags, home.rect());
    require(flags == clean, "Direct native composition missed the sleep flash without a reader");
    lookupReaderRefreshFlags(nullptr, flags, home.rect());
    require(flags == 4, "Direct native composition repeated the sleep flash");

    struct Reader final : QWidget, kobalt::RefreshDriverOverride
    {
    } reader;

    reader.driver = "hwtcon";
    setReaderRefreshWindow(&reader);
    const auto product = qgetenv("PRODUCT");
    const auto dither = quint64(1) << 21;
    QImage canvas(16, 16, QImage::Format_RGB32);
    QPainter painter(&canvas);
    auto send = [&](QBackingStore &store, const QRect &area) {
        flushReader(&store, area, store.window(), {}, { { area, 4 } });
    };
    const auto cover = [&](const char *model, bool delayed) {
        qputenv("PRODUCT", model);
        lookupDuringFlush = !delayed;
        for (bool cleanup : { false, true }) {
            request.begin(cleanup);
            prepareImagePaint(&frame, painter, ImageSurface::SleepFrame);
            request.painted(&frame);
            send(other, unrelated.rect());
            require(submittedFlags == 4, "Sleep image changed another window");
            send(native, home.rect());
            const auto expected = (cleanup ? clean : 4) | dither;
            require(submittedFlags == expected, "Qt6 cover lost dithering or changed waveform");
            if (delayed) {
                lookupReaderRefreshFlags(nullptr, flags, status);
                require(flags == 4, "Status consumed the deferred dither request");
                lookupReaderRefreshFlags(nullptr, flags, home.rect());
                require(flags == expected, "Deferred Qt6 lookup lost cover policy");
            }
            lookupReaderRefreshFlags(nullptr, flags, home.rect());
            require(flags == 4, "Cover policy leaked to another lookup");
            send(native, status);
            require(submittedFlags == 4, "Status repeated the cover policy");
        }
    };
    for (bool delayed : { false, true }) {
        cover("spaBW", delayed);
        cover("monzaKobo", delayed);
    }
    request.begin(true);
    prepareImagePaint(&frame, painter, ImageSurface::SleepFrame);
    request.painted(&frame);
    lookupReaderRefreshFlags(nullptr, flags, home.rect());
    require(flags == (clean | dither), "Direct composition lost cover policy");
    send(native, home.rect());
    require(submittedFlags == 4, "Direct composition left a pending cover");
    setReaderRefreshWindow(nullptr);
    qputenv("PRODUCT", product);
    nativeRefreshFlags = nullptr;
#else
    nativeFlush32 = nullptr;
#endif
    nativeFlush = nullptr;
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// Only the matching Home or My Books release can wait for the next screen.
void checkTileRelease()
{
    struct Grid final : QWidget, kobalt::RefreshDriverOverride
    {
        QRegion damage;

        void paintEvent(QPaintEvent *event) override { damage += event->region(); }
    } grid;

    grid.resize(600, 800);
    grid.driver = "hwtcon";
    QWidget container(&grid);
    container.setGeometry(grid.rect());
    QStackedLayout stack(&container);

    struct Library final : QWidget
    {
        // The adapter asks only whether this widget inherits GridLibraryView.
        void *qt_metacast(const char *type) override
        {
            return std::strcmp(type, "GridLibraryView") == 0 ? this : QWidget::qt_metacast(type);
        }
    } library;

    Grid reader;
    reader.driver = "hwtcon";
    stack.addWidget(&library);
    stack.addWidget(&reader);
    QWidget item(&library);
    item.setObjectName("GridViewItemWidget");
    const QRect area(50, 100, 160, 300);
    item.setGeometry(area);
    grid.show();
    grid.activateWindow();
    QApplication::processEvents();
    QDialog loading(&grid);
    QBackingStore store(grid.windowHandle());
    store.resize(grid.size());
    nativeFlush = captureSingleFlush<FlushFlags>;
    constexpr quint64 ordinary = quint64(1)
            << (Qt::WA_KoboEpdFlagCanCollide - Qt::WA_KoboEpdFlagsStart);
    auto paint = [&](QRect rect, quint64 policy) {
        submitted = {};
        flushReader(&store, rect, store.window(), {}, { { rect, policy } });
        return !submitted.isEmpty();
    };
    auto press = [&] {
        QElapsedTimer tap;
        tap.start();
        require(paint(area, ordinary | 1), "Lost the tile press");
        beginOpeningFeedback(&loading, tap);
    };
    press();
    require(!paint(area, ordinary), "Repeated the tile update before the reader");
    grid.damage = {};
    endOpeningFeedback(false);
    QApplication::processEvents();
    require(grid.damage.contains(area), "Cancellation did not clear the tile");
    // Firmware 6 hides the stack, prepares the reader, shows the stack and
    // only then makes the reader current. Back must show the grid again.
    press();
    require(!paint(area, ordinary), "Lost the release before the page push");
    readerPageAppearing();
    require(library.isVisible(), "Hid a visible grid");
    container.hide();
    readerPageAppearing();
    container.show();
    require(library.isHidden(), "Showed the library while pushing the reader");
    stack.setCurrentWidget(&reader);
    endOpeningFeedback(true);
    stack.setCurrentWidget(&library);
    require(library.isVisible(), "Back left the library hidden");
    press();
    require(!paint(area, ordinary), "Lost the next tile release");
    container.hide();
    readerPageAppearing();
    endOpeningFeedback(false);
    container.show();
    require(library.isVisible(), "A refused push left the grid hidden");
    press();
    require(!paint(area, ordinary) && paint(area, ordinary), "Deferred more than one release");
    endOpeningFeedback(true);
    press();
    require(paint(area.translated(160, 0), ordinary) && paint(area, ordinary),
            "An unrelated update did not disarm the release");
    press();
    require(paint(area, ordinary | 8), "Deferred a full refresh");
    press();
    item.hide();
    require(paint(area, ordinary), "Deferred an update after the tile disappeared");
    item.show();
    press();
    loading.show();
    require(paint(area, ordinary), "Deferred an update under the opening dialog");
    loading.hide();
    grid.driver = "mxcfb";
    press();
    require(paint(area, ordinary), "Deferred an update on another backend");
    grid.driver = "hwtcon";
    item.setObjectName("other");
    press();
    require(paint(area, ordinary), "Deferred an update outside My Books");
    endOpeningFeedback(true);

    struct HomeBook final : QWidget
    {
        using QWidget::QWidget;

        void *qt_metacast(const char *type) override
        {
            return std::strcmp(type, "SingleBookHomeWidget") == 0 ? this
                                                                  : QWidget::qt_metacast(type);
        }
    } book(&library);

    grid.activateWindow();
    QApplication::processEvents();
    item.hide();
    book.setGeometry(area);
    book.show();
    // Observed on 6.1. Both paints ask for Direct and AutoImage.
    constexpr quint64 home = 0x2000800021ULL;
    const auto pressHome = [&] {
        QElapsedTimer tap;
        tap.start();
        require(paint(area, home), "Lost the Home press");
        beginOpeningFeedback(&loading, tap);
    };
    require(paint(area, home) && paint(area, home), "Deferred Home without an accepted book");
    QObject contact;
    const auto product = qgetenv("PRODUCT");
    qputenv("PRODUCT", "spaColour");
    const auto touch = [&](const QPoint &point) {
        QMouseEvent down(QEvent::MouseButtonPress, point, grid.mapToGlobal(point), Qt::LeftButton,
                         Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&contact, &down);
    };
    touch(area.center());
    require(paint(area, home) && submittedFlags == home, "Changed a disabled Home press");
    setHomePressEnabled(true);
    touch(area.center());
    require(paint(area, home) && submittedFlags == 0x800025, "Home lost its direct outline");
    require(paint(area, home) && submittedFlags == home, "Changed a native Home release");
    touch(area.topLeft() - QPoint(2, 2));
    require(paint(area, home) && submittedFlags == home, "Changed an unrelated Home book");
    touch(area.center());
    QEvent cancel(QEvent::TouchCancel);
    QCoreApplication::sendEvent(&contact, &cancel);
    require(paint(area, home) && submittedFlags == home, "Reused a cancelled press");
    qputenv("PRODUCT", "spaBW");
    setHomePressEnabled(true);
    touch(area.center());
    require(paint(area, home) && submittedFlags == home, "Changed a monochrome Home press");
    setHomePressEnabled(false);
    qputenv("PRODUCT", product);
    pressHome();
    require(!paint(area, home), "Repeated the Home update before the reader");
    grid.damage = {};
    endOpeningFeedback(false);
    QApplication::processEvents();
    require(grid.damage.contains(area), "Cancellation did not clear the Home highlight");
    pressHome();
    require(!paint(area, home), "Missed the next Home release");
    require(paint(area, home), "Deferred a second Home update");
    endOpeningFeedback(true);
    pressHome();
    require(!paint(area, home), "Home cleared the highlight before the first page");
    stack.setCurrentWidget(&reader);
    setReaderRefreshWindow(&reader);
    const auto cleanup = [&] {
        requestScreenCleanup(&reader);
        require(paint(reader.rect(), 0) && submitted == QRegion(reader.rect()),
                "Missed the full cleanup on Home opening");
        return submittedFlags;
    };
    require(cleanup() == 0x2000000009ULL, "Queued the first Home page or changed its waveform");
    endOpeningFeedback(true);
    require(cleanup() == 0x2000000008ULL, "Changed a later reader cleanup");
    setReaderRefreshWindow(nullptr);
    stack.setCurrentWidget(&library);
    pressHome();
    require(paint(area, ordinary) && paint(area, home), "Deferred a mismatched Home release");
    pressHome();
    book.hide();
    require(paint(area, home), "Deferred an update after the Home book disappeared");
    book.show();
    pressHome();
    require(paint(area.translated(160, 0), home) && paint(area, home),
            "Deferred Home after unrelated damage");
    pressHome();
    beginOpeningFeedback(&loading, QElapsedTimer{});
    require(paint(area, home), "Deferred Home without a valid press");
    endOpeningFeedback(true);
    {
        loading.resize(grid.size());
        loading.setModal(true);
        loading.show();
        QBackingStore logo(loading.windowHandle());
        auto submit = [&](const QRect &damage) {
            submitted = {};
            flushReader(&logo, damage, logo.window(), {}, { { damage, 8 } });
            require(submitted == damage, "Opening lost a frame");
            return submittedFlags;
        };
        constexpr auto direct = quint64(1)
                << (Qt::WA_KoboEpdWfModeDirect - Qt::WA_KoboEpdFlagsStart);
        constexpr auto partial = quint64(1)
                << (Qt::WA_KoboEpdUpdateModePartial - Qt::WA_KoboEpdFlagsStart);
        loading.setProperty("kobalt_opening_logo", true);
        require(submit(loading.rect()) == (direct | partial),
                "Light logo needs a direct partial refresh");
        require(submit(area) == 8, "Changed a partial Cancel repaint");
        loading.setProperty("kobalt_revealing_reader", true);
        require(submit(loading.rect()) == 8, "Changed the page reveal");
        loading.setProperty("kobalt_revealing_reader", QVariant());
        loading.setProperty("kobalt_opening_logo", QVariant());
        require(submit(loading.rect()) == 8, "Changed the progress screen");
        loading.hide();
    }
    nativeFlush = nullptr;
}
#endif

// The same reading and cleanup requests reach both MTK adapters with their native flags.
void checkReaderRefresh()
{
    QWidget stock;
    stock.resize(300, 400);
    stock.show();

    struct ReaderDialog final : QDialog, kobalt::RefreshDriverOverride
    {
    } reader;

    reader.setModal(true);
    reader.resize(stock.size());
    reader.driver = "hwtcon";
    QWidget page(&reader);
    page.setGeometry(reader.rect());
    reader.show();
    QApplication::processEvents();
    QBackingStore store(reader.windowHandle()), stockStore(stock.windowHandle());
    store.resize(reader.size());
    stockStore.resize(stock.size());
    require(!ownsDisplayUpdate(), "Applied reader padding to stock Nickel");
    setReaderRefreshWindow(&reader);
    require(ownsDisplayUpdate(), "Reader updates missed the display hook");
    {
        QDialog child(&reader);
        child.setModal(true);
        child.show();
        require(ownsDisplayUpdate(), "Reader dialog lost display corrections");
        QDialog other(&stock);
        other.setModal(true);
        other.show();
        require(!ownsDisplayUpdate(), "Nickel dialog inherited display corrections");
    }
    setReaderRefreshWindow(nullptr);
    require(!ownsDisplayUpdate(), "Reader padding leaked into Nickel");
    setReaderRefreshWindow(&reader);
    kobalt::nextAnimationIoctl = [](int, unsigned long, void *) { return 0; };
    nativeFlush = captureSingleFlush<FlushFlags>;
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    const quint64 full = quint64(1) << 3, partial = quint64(1) << 2;
    const quint64 image = quint64(1) << 37, text = quint64(1) << 38;
    const quint64 darkFlag = quint64(1) << 36, screenFlush = 1;
#else
    const auto bit = [](Qt::WidgetAttribute attribute) {
        return quint64(1) << (attribute - Qt::WA_KoboEpdFlagsStart);
    };
    const auto full = bit(Qt::WA_KoboEpdUpdateModeFull);
    const auto partial = bit(Qt::WA_KoboEpdUpdateModePartial);
    const auto image = bit(Qt::WA_KoboEpdWfModeAutoImage);
    const auto text = bit(Qt::WA_KoboEpdWfModeAutoText);
    const auto darkFlag = bit(Qt::WA_KoboEpdFlagDarkMode);
    const auto screenFlush = bit(Qt::WA_KoboEpdScreenFlush);
    const auto product = qgetenv("PRODUCT");
    const auto platform = qgetenv("PLATFORM");
    QImage canvas(16, 16, QImage::Format_RGB32);
    QPainter painter(&canvas);
    const auto preview = [&](const char *model, const char *board, const char *driver,
                             bool ordered) {
        qputenv("PRODUCT", model);
        qputenv("PLATFORM", board);
        reader.driver = driver;
        const auto first = QRect(0, 0, 300, 200);
        const auto last = QRect(0, 200, 300, 200);
        const auto paint = [&] {
            flushReader(&store, reader.rect(), store.window(), {},
                        { { first, text | full }, { last, text | full } });
            return submittedFlags;
        };
        const auto ordinary = paint();
        const auto dither = ordered ? quint64(1) << 21 : 0;
        require(!(ordinary & (quint64(1) << 21)), "Qt6 controls requested dithering");
        prepareImagePaint(&page, painter, ImageSurface::Preview);
        require(paint() == (ordinary | dither),
                "Qt6 merged preview changed waveform or used the wrong dithering policy");
        require(paint() == ordinary, "Qt6 preview changed the next paint");
        prepareImagePaint(&page, painter, ImageSurface::ViewerGesture);
        require(paint() == (ordinary | dither),
                "Qt6 panning changed the hardware dithering policy");
        // A later gesture frame can be replaced before its backing store flushes.
        prepareImagePaint(&page, painter, ImageSurface::ViewerGesture);
        prepareImagePaint(&page, painter, ImageSurface::ViewerSettled);
        flushReader(&store, reader.rect(), store.window(), {}, { { reader.rect(), image | full } });
        require(submittedFlags == (image | full),
                "Qt6 dithered the settled viewer twice or changed its waveform");
        require(paint() == ordinary, "Qt6 viewer changed the next paint");
        prepareImagePaint(&page, painter, ImageSurface::Illustration);
        require(paint() == (ordinary | dither), "Qt6 illustration lost its display policy");
    };
    // A tab and its contents share one partial text update on i.MX.
    reader.driver = "mxc_epdc_fb";
    const QRect tab(0, 40, 60, 40), body(60, 20, 240, 300);
    const auto bounds = tab.united(body);
    submittedCount = 0;
    flushReader(&store, QRegion(tab) + body, store.window(), {},
                { { tab, text | partial }, { body, text | full }, { bounds, 0 } });
    require(submittedCount == 1 && submitted == QRegion(bounds)
                    && submittedFlags == (text | partial),
            "Qt6 split an i.MX tab change or drove unchanged text in full mode");
    preview("io", "mx6sll-ntx", "mxc_epdc_fb", true);
    preview("luna", "mx6ull-ntx", "mxc_epdc_fb", false);
    preview("monzaKobo", "mt8113t-ntx", "hwtcon", true);
    // The compositor can look up the original widget policy again during a flush.
    nativeRefreshFlags = [](void *, quint64 &flags, const QRect &) {
        flags &= ~(quint64(1) << 21);
    };
    lookupDuringFlush = true;
    preview("spaKoboColour", "mt8113t-ntx", "hwtcon", true);
    lookupDuringFlush = false;
    nativeRefreshFlags = nullptr;
    preview("spaKoboBW", "mt8113t-ntx", "hwtcon", true);
    qputenv("PRODUCT", product);
    qputenv("PLATFORM", platform);
#endif
    const QRect damage(10, 20, 50, 60);
    for (bool dark : { false, true }) {
        kobalt::ui::WidgetTheme::setDark(&reader, dark);
        const auto theme = dark ? darkFlag : 0;
        const auto ordinary = text | full | theme;
        const auto cleanup = image | full | theme;
        auto send = [&](QBackingStore &backing, quint64 flags) {
            submitted = {};
            submittedFlags = 0;
            flushReader(&backing, damage, backing.window(), {}, { { damage, flags } });
        };
        if (dark) {
            send(store, ordinary);
            require(submitted == QRegion(reader.rect()) && submittedFlags == cleanup,
                    "Entering dark mode did not clean the entire reader");
        }
        requestReadingRefresh(&page,
                              { RefreshIntent::ReadingText, {}, PageTurnRefresh::Standard, 0 });
        send(store, ordinary);
        require(submitted == QRegion(damage) && submittedFlags == (text | partial | theme),
                "Ordinary text turn changed its damage or partial reading waveform");

        requestReadingRefresh(&page,
                              { RefreshIntent::ReadingText, {}, PageTurnRefresh::Strong, 1 });
        send(store, ordinary);
        require(submitted == QRegion(reader.rect()) && submittedFlags == (ordinary | screenFlush),
                "Strong text turn did not use full mode and the reading waveform over the screen");

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        reader.driver = "mxc_epdc_fb";
        for (auto strength : { PageTurnRefresh::Standard, PageTurnRefresh::Strong }) {
            const bool strong = strength == PageTurnRefresh::Strong;
            requestReadingRefresh(&page,
                                  { RefreshIntent::ReadingText, {}, strength, strong ? 1 : 0 });
            send(store, text | partial | theme);
            const auto mode = strong ? full | screenFlush : partial;
            require(submitted == QRegion(reader.rect()) && submittedFlags == (text | theme | mode),
                    "i.MX strength lost the reading waveform, mode or screen coverage");
        }
        requestScreenCleanup(&reader);
        requestReadingRefresh(&page,
                              { RefreshIntent::ReadingText, {}, PageTurnRefresh::Strong, 1 });
        send(store, text | partial | theme);
        require(submitted == QRegion(reader.rect()) && submittedFlags == cleanup,
                "Strong replaced a scheduled i.MX cleanup");
        reader.driver = "hwtcon";
#endif
        const PageRefreshContent illustration{ QRegion(damage), QRegion(damage), false };
        requestReadingRefresh(
                &page, { RefreshIntent::ReadingPage, illustration, PageTurnRefresh::Standard, 0 });
        send(store, ordinary);
        require(submitted == QRegion(reader.rect()) && submittedFlags == (ordinary | screenFlush),
                "Illustrated turn changed its full-mode reading waveform");

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        qputenv("PRODUCT", "spaBW");
        requestReadingRefresh(
                &page, { RefreshIntent::ReadingPage, illustration, PageTurnRefresh::Standard, 0 });
        prepareImagePaint(&page, painter, ImageSurface::Illustration);
        send(store, ordinary);
        require(submitted == QRegion(reader.rect())
                        && submittedFlags == (ordinary | screenFlush | (quint64(1) << 21)),
                "Qt6 illustration lost ordered dithering or changed the reading waveform");
        // Turning away still needs the old image area repaired.
        requestReadingRefresh(
                &page, { RefreshIntent::ReadingPage, illustration, PageTurnRefresh::Standard, 0 });
        send(store, ordinary);
        require(submittedFlags == (ordinary | screenFlush), "Illustration changed incoming text");
        qputenv("PRODUCT", product);
#endif
        requestScreenCleanup(&reader);
        send(stockStore, partial);
        require(submitted == QRegion(damage) && submittedFlags == partial,
                "Reader cleanup affected an unrelated Nickel flush");
        requestReadingRefresh(
                &page, { RefreshIntent::ReadingPage, illustration, PageTurnRefresh::Strong, 1 });
        send(store, ordinary);
        require(submitted == QRegion(reader.rect()) && submittedFlags == cleanup,
                "Explicit cleanup lost its waveform or did not replace the illustrated turn");
        send(store, ordinary);
        require(submitted == QRegion(damage) && submittedFlags == ordinary,
                "Explicit cleanup or turn intent repeated on a later flush");
    }
    reader.hide();

    struct EmbeddedReader final : QWidget, kobalt::RefreshDriverOverride
    {
        using QWidget::QWidget;
    };

    EmbeddedReader embedded(&stock);
    embedded.setGeometry(stock.rect());
    embedded.driver = "hwtcon";
    embedded.show();
    QDialog opening(&stock);
    opening.setModal(true);
    opening.show();
    QApplication::processEvents();
    setReaderRefreshWindow(&embedded);
    require(!ownsDisplayUpdate(), "Nickel dialog exposed the covered reader");
    requestScreenCleanup(&embedded);
    const auto paint = [&] {
        flushReader(&stockStore, damage, stockStore.window(), {}, { { damage, text | partial } });
    };
    paint();
    require(screenCleanupPending(&embedded), "A modal dialog consumed the reader cleanup");
    revealReader(&opening, &embedded);
    paint();
    require(!screenCleanupPending(&embedded) && submitted == QRegion(embedded.rect())
                    && submittedFlags == (image | full),
            "The first page did not consume the cleanup under the opening dialog");
    opening.hide();
    paint();
    require(submitted == QRegion(damage) && submittedFlags == (text | partial),
            "A footer update repeated the book-open cleanup");
    kobalt::nextAnimationIoctl = nullptr;
    setReaderRefreshWindow(nullptr);
    nativeFlush = nullptr;
}
} // namespace

static void checkUpdateChannels()
{
    using namespace kobalt;
    UpdateChannel saved = UpdateChannel::Beta;
    UpdateOffer pending;
    UpdateChannel checked = saved;
    const CheckForUpdate check = [&](UpdateChannel channel, UpdateCheckMode mode,
                                     UpdateOffer offer) {
        require(mode == UpdateCheckMode::Manual, "the check button requests an interactive check");
        checked = channel;
        pending = std::move(offer);
    };
    bool automatic = false;
    const UpdateChannelPreference preference{ [&] { return saved; },
                                              [&](UpdateChannel value) { saved = value; },
                                              [&] { return automatic; },
                                              [&](bool value) { automatic = value; } };
    AboutPage withoutUpdater;
    require(!withoutUpdater.findChild<QWidget *>("manageUpdates")
                    && !withoutUpdater.findChild<QPushButton *>("checkForUpdate"),
            "About hides both controls when the updater is unavailable");
    QWidget host;
    host.resize(1024, 1100);
    host.show();
    UpdateSettingsModal *sheet = nullptr;
    AboutPage about(&host, [&] {
        sheet = new UpdateSettingsModal(&host, check, preference);
        sheet->dismissed = [&] { sheet->hide(); };
        sheet->show();
    });
    auto *manage = about.findChild<QPushButton *>("manageUpdates");
    require(manage && !about.findChild<QWidget *>("updateChannels"),
            "About has a separate Manage updates button");
    manage->click();
    require(sheet && !pending, "opening the sheet does not check for a release");
    auto *scheduleRow = sheet->findChild<QPushButton *>("automaticUpdateChecks");
    auto *off = sheet->findChild<QCheckBox *>("automaticUpdatesOff");
    auto *daily = sheet->findChild<QCheckBox *>("automaticUpdatesDaily");
    require(scheduleRow && off && daily && !daily->isVisible(),
            "schedule choices are in a separate picker");
    scheduleRow->click();
    require(off->isVisible() && off->isChecked() && !off->accessibleDescription().isEmpty()
                    && !daily->accessibleDescription().isEmpty(),
            "the picker explains both choices and defaults to Off");
    daily->click();
    require(automatic && !pending && scheduleRow->isVisible(),
            "Daily saves the preference and returns without checking");
    auto *beta = sheet->findChild<QCheckBox *>("updateBeta");
    auto *nightly = sheet->findChild<QCheckBox *>("updateNightly");
    auto *button = sheet->findChild<QPushButton *>("checkForUpdate");
    require(beta && nightly && button && beta->isChecked(), "About honors a saved Beta choice");
    const auto action = [&](const char *name) {
        for (auto *item : sheet->findChildren<QPushButton *>(name))
            if (item->isVisible())
                return item;
        return static_cast<QPushButton *>(nullptr);
    };
    require(button->height() == scheduleRow->height(),
            "all update actions have the same row height");
    button->click();
    require(pending && action("cancelUpdateCheck") && !button->isVisible(),
            "checking opens a cancellable modal");
    pending("You have the latest version", {});
    require(action("closeUpdateResult") && !button->isVisible(), "results open in a notice");
    action("closeUpdateResult")->click();
    require(button->isVisible(), "closing the notice restores Manage updates");
    button->click();
    action("cancelUpdateCheck")->click();
    auto *channelRow = sheet->findChild<QPushButton *>("updateChannels");
    require(channelRow && !nightly->isVisible(), "channel choices appear only in the picker");
    channelRow->click();
    require(nightly->isVisible() && !button->isVisible(),
            "the radio picker replaces the management card");
    nightly->click();
    require(!nightly->isVisible() && button->isVisible(),
            "choosing a channel returns to Manage updates");
    bool installed = false;
    pending("v1.2.2", [&] { installed = true; });
    button->click();
    require(!installed && checked == UpdateChannel::Nightly && saved == checked,
            "changing channel discards the earlier offer and checks the selected channel");
    pending("v1.0-beta.12", [&] { installed = true; });
    require(action("updateNotNow") && action("updateNow"),
            "manual and automatic offers use the same actions");
    action("updateNotNow")->click();
    require(!installed && button->isVisible(), "Not Now returns without installing");
    button->click();
    pending("v1.0-beta.12", [&] { installed = true; });
    action("updateNow")->click();
    require(installed, "the current offer installs after confirmation");
    require(!sheet->isVisible(), "confirmation dismisses the sheet before installing");
    manage->click();
    require(sheet->findChild<QCheckBox *>("automaticUpdatesDaily")->isChecked(),
            "About restores automatic checks");
    require(sheet->findChild<QCheckBox *>("updateNightly")->isChecked(),
            "About restores the saved channel");
    sheet->findChild<QPushButton *>("automaticUpdateChecks")->click();
    sheet->findChild<QCheckBox *>("automaticUpdatesOff")->click();
    require(!automatic, "Off disables the saved daily check");
}

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    checkReadingCpus();
    checkUpdateReturn();
    checkErrorAlert();
    pewter::dictionary::check();
    {
        kobalt::BrowserHandoff handoff;
        QWidget reader, mainWindow;
        mainWindow.setObjectName("MainWindow");
        QWidget browser(&mainWindow);
        browser.setObjectName("N3BrowserView");
        browser.hide();
        reader.show();
        handoff.begin(&reader, [] { return true; }, false);
        mainWindow.show();
        require(reader.isVisible(), "Opening the native main window hid the reader too early");
        browser.show();
        require(reader.isHidden() && kobalt::BrowserHandoff::activeFor(&reader),
                "Full-screen browser did not take over from the reader");
        browser.hide();
        require(reader.isVisible() && !kobalt::BrowserHandoff::activeFor(&reader),
                "Leaving the full-screen browser did not restore the reader");
    }
    checkUpdateChannels();
    checkSleepRefresh();
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    checkTileRelease();
#endif
    checkReaderRefresh();
    checkBattery();
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    checkBrowserLayout();
#endif
    pewter::options().powerBook = { { "ContentID", "finished" }, { "ReadStatus", 2 } };
    pewter::clearCalls();
    require(kobalt::nickel::nativePowerBook() == pewter::options().powerBook,
            "read the finished volume selected for the native power view");
    requireNames(pewter::callNames(),
                 QList<QByteArray>{ "N3PowerWorkflowManager::getLatestVolume" },
                 "power selection uses the cached volume");
    require(!kobalt::nativeLandscapeBezelOnLeft(), "other panels keep the standard landscape turn");
    pewter::options().claraColour = true;
    require(kobalt::nativeLandscapeBezelOnLeft(), "Clara Colour reverses landscape");
    pewter::options().claraColour = false;
    pewter::options().claraBW = true;
    require(kobalt::nativeLandscapeBezelOnLeft(), "Clara BW reverses landscape");
    pewter::options().claraBW = false;
    for (bool cover : { false, true }) {
        for (bool full : { false, true }) {
            for (bool info : { false, true }) {
                pewter::options().sleepShowCover = cover;
                pewter::options().sleepFullScreen = full;
                pewter::options().sleepInfo = info;
                pewter::clearCalls();
                const auto preview = kobalt::nativeSleepPreview();
                require(preview.showCover == cover && preview.fullScreen == full
                                && preview.showInfo == info,
                        "preview must read current native power settings");
                requireNames(pewter::callNames(),
                             QList<QByteArray>({ "Settings::construct", "Settings::destroy" }),
                             "native settings are released after each query");
            }
        }
    }
    Volume volume(new VolumeData);
    for (bool tolino : { false, true }) {
        pewter::options().tolino = tolino;
        require(kobalt::nativeReaderSleepScreenAvailable(), "sleep screens support both brands");
        const auto services = kobalt::nickel::readerHostServices();
        require(services.hardware.brand
                        == (tolino ? kobalt::ReaderBrand::Tolino : kobalt::ReaderBrand::Kobo),
                "host reports the active Nickel brand");
        require(services.lifecycle.preferEmbeddedSleepCover == tolino,
                "Tolino prefers the embedded sleep cover");
        require(kobalt::nativeReaderCoverPath(nullptr).isEmpty(), "missing volume has no cover");
        require(kobalt::nativeReaderCoverPath(&volume).isEmpty(), "empty image ID has no cover");
        volume.data->values["ImageID"] = QStringLiteral("default");
        require(kobalt::nativeReaderCoverPath(&volume).isEmpty(), "default image is not a cover");
        volume.data->values["ImageID"] = QStringLiteral("book");
        pewter::clearCalls();
        requireSame(kobalt::nativeReaderCoverPath(&volume), QStringLiteral("/covers/book-N3_FULL"),
                    "both brands use the full-size native cover");
        requireSame(pewter::find("Image::getFileName")->arguments.value("type"),
                    QStringLiteral("N3_FULL"), "cover lookup requests the full-size image");
        pewter::clearCalls();
        requireSame(kobalt::nativeReaderCoverPath(&volume, kobalt::NativeCoverSize::Grid),
                    QStringLiteral("/covers/book-N3_LIBRARY_GRID"),
                    "both brands use the grid thumbnail for opening");
        requireSame(pewter::find("Image::getFileName")->arguments.value("type"),
                    QStringLiteral("N3_LIBRARY_GRID"), "opening never requests sleep artwork");
        volume.data->values.clear();
    }
    {
        // The Library and the books it opens read Large Print Mode from the
        // host; only books opened from Nickel get it from the coordinator.
        const auto services = kobalt::nickel::readerHostServices();
        require(bool(services.display.textScale), "host reports Nickel's Large Print scale");
        application.setProperty("fontScale", 1.5);
        requireSame(services.display.textScale(), 1.5, "Large Print reaches the Library");
        application.setProperty("fontScale", QVariant());
        requireSame(services.display.textScale(), 1.0, "no Large Print leaves the standard size");
    }
    std::puts("PASS native UI sleep, covers and battery");
    return 0;
}
