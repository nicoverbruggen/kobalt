#include "app/reader/annotations/annotation_exporter.h"
#include "services.h"
#include "simulated_radios.h"
#include "storage/profile_database.h"
#include "support/main_thread.h"
#include "support/strings.h"
#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include "ui/controls/keyboard.h"
#include "ui/style/fonts.h"
#include <QGuiApplication>
#include <QDesktopServices>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPointer>
#include <QTime>
#ifdef Q_OS_MACOS
#  include <sys/sysctl.h>
#else
#  include <QSysInfo>
#endif

namespace kobalt::desktop {
namespace {
class Light final : public LightControls
{
public:
    bool initialize() override { return false; }

    bool hasWarmth() const override { return false; }

    int warmth() const override { return 0; }

    int warmthMinimum() const override { return 0; }

    int warmthMaximum() const override { return 0; }

    int warmthStep() const override { return 1; }

    bool automaticWarmth() const override { return false; }

    int setWarmth(int) override { return 0; }

    bool saveWarmth() override { return false; }

    bool setAutomaticWarmth(bool) override { return false; }

    bool beginGesture() override { return false; }

    int setGestureLevel(int) override { return 0; }

    void finishGesture(bool) override { }

    int brightness() const override { return 0; }

    bool gesturing() const override { return false; }
};

class Dictionary final : public DictionaryService
{
public:
    QVector<DictionaryChoice> choices() const override { return {}; }

    bool select(const QString &, const QString &, QString *error) override
    {
        if (error)
            *error = QStringLiteral("No dictionary installed.");
        return false;
    }

    DictionaryResult lookup(const QString &, const QString &word) override
    {
        DictionaryResult result;
        result.word = word;
        result.error = QStringLiteral("No dictionary installed.");
        return result;
    }
};

class Presentation final : public WindowPresentation
{
    std::function<bool(const QImage &)> frame;

public:
    explicit Presentation(std::function<bool(const QImage &)> frame) : frame(std::move(frame)) { }

    bool supportsSleepScreen() const override { return bool(frame); }

    bool presentSleepScreen(QImage image, Qt::ScreenOrientation, bool) override
    {
        return frame && frame(image);
    }

    bool updateSleepScreen(QImage image, const QRect &) override { return frame && frame(image); }

    void pauseBackground(bool) override { }

    void resumeBackground() override { }

    void resumeAndRepaintBackground() override { }

    void acceptHandoff(QDialog &, const std::function<void()> &accept) override { accept(); }
};
} // namespace

QString removeDesktopProfile(const QString &root)
{
    mainthread::AllowBlocking closing("desktop profile reset");
    mainthread::blocking("desktop profile reset");
    const QFileInfo profile(root);
    if (!profile.isAbsolute() || !profile.isDir() || profile.isSymLink()
        || profile.canonicalFilePath() != QDir::cleanPath(root) || QDir(root).isRoot())
        return QObject::tr("Cannot reset this profile folder: %1").arg(root);
    const auto database = storage::inspectProfileDatabase(root + "/config");
    if (database == storage::ProfileDatabaseState::InUse
        || database == storage::ProfileDatabaseState::Unavailable)
        return QObject::tr("The profile database is unavailable or in use.");
    storage::closeProfile();
    // Move the whole profile first so a failed deletion cannot leave a partly reset profile.
    QTemporaryDir retired(profile.dir().filePath(".kobalt-reset-XXXXXX"));
    if (!retired.isValid() || !QDir().rename(root, retired.filePath("profile")))
        return QObject::tr("Cannot move the old profile out of %1.").arg(root);
    if (!retired.remove())
        return QObject::tr("The profile was reset, but some old files remain in %1.")
                .arg(retired.path());
    return {};
}

PresentationFactory windowPresentation(std::function<bool(const QImage &)> sleepFrame)
{
    return [frame = std::move(sleepFrame)](QWidget *) {
        return std::make_unique<Presentation>(frame);
    };
}

ReaderHostServices readerHostServices()
{
    ReaderHostServices result;
    result.integrations.annotationExporter = [](QWidget *reader) {
        return reader::pickerAnnotationExporter(reader, reader);
    };
    result.hardware.rightClickAnnotations = true;
#ifdef Q_OS_MACOS
    result.hardware.deviceName = QStringLiteral("Mac");
    char model[256] = {};
    size_t modelSize = sizeof(model);
    if (::sysctlbyname("hw.model", model, &modelSize, nullptr, 0) == 0 && modelSize > 1)
        result.hardware.deviceName =
                QString::fromLatin1(model, int(qMin(modelSize - 1, sizeof(model) - 1)));
#else
    result.hardware.deviceName = QSysInfo::prettyProductName();
#endif
    // The desktop app has no update source yet. It shows the update controls
    // and always reports the latest version, so they can be tested and captured.
    result.integrations.checkForUpdate = [](UpdateChannel, UpdateCheckMode, UpdateOffer offer) {
        offer(strings::get("about.update_current"), {});
    };
    result.display.colorDisplay = [] { return true; };
    result.integrations.browserAvailable = [] { return true; };
    result.integrations.openBrowser = [](const QUrl &url, QWidget *, BrowserMode) {
        return url.isValid() && !url.host().isEmpty()
                && (url.scheme() == "http" || url.scheme() == "https")
                && QDesktopServices::openUrl(url);
    };
    result.lifecycle.clock = [] { return QTime::currentTime().toString("HH:mm"); };
    result.hardware.battery = [] { return BatteryStatus{}; };
    result.hardware.pageButtons = [] { return false; };
    result.hardware.reverseLandscapeButtons = [] { return false; };
    result.hardware.pageButtonDirection = [](QKeyEvent *event) {
        switch (event->key()) {
        case Qt::Key_VolumeDown:
        case Qt::Key_PageDown:
            return 1;
        case Qt::Key_VolumeUp:
        case Qt::Key_PageUp:
            return -1;
        default:
            return 0;
        }
    };
    result.display.fontFamilies = [] { return QStringList{}; };
    result.display.uiFont = [] { return ui::interfaceFont(); };
    result.lifecycle.suspended = [] {
        return QGuiApplication::applicationState() != Qt::ApplicationActive;
    };
    result.hardware.lightAvailable = [] { return false; };
    result.display.desktopUi = true;
    result.display.screenRefreshSupported = [] { return true; };
    result.display.strongPageTurnRefreshSupported = [] { return true; };
    result.display.softwarePageAnimations = true;
    result.display.animationSupport = [] { return PageAnimationSupport::Supported; };
    result.display.cancelAnimation = [] { };
    result.hardware.light = [](QWidget *) { return std::make_unique<Light>(); };
    result.integrations.dictionary = [] { return std::make_unique<Dictionary>(); };
    result.integrations.keyboard = ui::makeWidgetKeyboard;
    result.display.presentation = windowPresentation();
    addSimulatedRadios(result.hardware, result.diagnostics);
    return result;
}
} // namespace kobalt::desktop
