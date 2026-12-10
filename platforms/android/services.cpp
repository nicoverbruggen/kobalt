#include "annotation_export.h"
#include "app/reader/views/annotation_exporter.h"
#include "services.h"
#include "update_url.h"
#include "updates.h"
#include "dictionaries/stardict.h"
#include <QStandardPaths>
#include "runtime.h"
#include "light.h"
#include "ui/style/fonts.h"
#include <QCoreApplication>
#include <QGuiApplication>
#include <QDesktopServices>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPointer>
#include <QJniObject>
#include <QJsonDocument>

namespace kobalt::android {
namespace {
class Keyboard final : public KeyboardController
{
public:
    explicit Keyboard(QWidget *editor) : editor(editor) { }

    bool show() override
    {
        if (!editor)
            return false;
        editor->setFocus();
        showKeyboard();
        return true;
    }

    void hide() override { hideKeyboard(); }

    void place() override { }

private:
    QPointer<QWidget> editor;
};

class Presentation final : public WindowPresentation
{
public:
    void pauseBackground(bool) override { }

    void resumeBackground() override { }

    void resumeAndRepaintBackground() override { }

    void acceptHandoff(QDialog &, const std::function<void()> &accept) override { accept(); }
};
} // namespace

ReaderHostServices readerHostServices()
{
    ReaderHostServices result;
    result.annotationExporter = [](QWidget *reader) {
        return reader::pickerAnnotationExporter(reader, reader, writeAnnotationExport);
    };
    const auto model =
            QJniObject::getStaticObjectField("android/os/Build", "MODEL", "Ljava/lang/String;")
                    .toString()
                    .trimmed();
    const auto maker = QJniObject::getStaticObjectField("android/os/Build", "MANUFACTURER",
                                                        "Ljava/lang/String;")
                               .toString()
                               .trimmed();
    result.deviceName =
            model.startsWith(maker, Qt::CaseInsensitive) ? model : (maker + " " + model).trimmed();
    if (result.deviceName.isEmpty())
        result.deviceName = QStringLiteral("Android");
    if (nightlyBaseUrl[0]) {
        result.checkForUpdate = checkAndroidUpdate;
        result.updateWifiConnected = [] {
            return bool(QNativeInterface::QAndroidApplication::context().callMethod<jboolean>(
                    "updateWifiConnected"));
        };
    }
    result.systemRotation = true;
    result.showNativeReaderOptions = false;
    result.browserAvailable = [] { return true; };
    result.openBrowser = [](const QUrl &url, QWidget *, BrowserMode) {
        return url.isValid() && !url.host().isEmpty()
                && (url.scheme() == "http" || url.scheme() == "https")
                && QDesktopServices::openUrl(url);
    };
    result.clock = [] {
        const QJniObject context = QNativeInterface::QAndroidApplication::context();
        return context.callMethod<QString>("clockText");
    };
    result.battery = [] {
        const auto value = battery();
        return BatteryStatus{ value.percent, value.charging };
    };
    const int buttons = volumeButtons();
    result.pageButtons = [buttons] { return buttons != 0; };
    result.buttonControls = [buttons] { return pageButtons::volume(buttons); };
    result.reverseLandscapeButtons = [] { return false; };
    result.pageButtonDirection = [](QKeyEvent *event) {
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
    result.fontFamilies = [] { return QStringList{}; };
    result.uiFont = [] { return ui::interfaceFont(); };
    result.deferKosync = [](const QJsonObject &job) {
        const auto text = QString::fromUtf8(QJsonDocument(job).toJson(QJsonDocument::Compact));
        QJniObject::callStaticMethod<void>(
                "org/kobalt/android/KosyncWork", "enqueue",
                "(Landroid/content/Context;Ljava/lang/String;)V",
                QNativeInterface::QAndroidApplication::context().object(),
                QJniObject::fromString(text).object<jstring>());
    };
    result.suspended = [] { return QGuiApplication::applicationState() != Qt::ApplicationActive; };
    result.lightAvailable = [] { return lightAvailable(); };
    result.textScale = [] {
        // The system font size from Settings, read when the Library shows and when each book opens.
        const QJniObject context = QNativeInterface::QAndroidApplication::context();
        const auto configuration =
                context.callObjectMethod("getResources", "()Landroid/content/res/Resources;")
                        .callObjectMethod("getConfiguration",
                                          "()Landroid/content/res/Configuration;");
        return configuration.isValid() ? qreal(configuration.getField<jfloat>("fontScale"))
                                       : qreal(1);
    };
    const auto brand =
            QJniObject::getStaticObjectField("android/os/Build", "BRAND", "Ljava/lang/String;")
                    .toString();
    const bool boox = maker.compare("ONYX", Qt::CaseInsensitive) == 0
            || brand.compare("ONYX", Qt::CaseInsensitive) == 0;
    bool colorDisplay = true;
    if (boox) {
        // BOOX uses RGB surfaces even on grayscale panels. Some firmware identifies the
        // commercial model in PRODUCT instead of MODEL.
        const auto colorPanel = [](QString id) {
            id = id.toLower().remove(' ');
            return id.contains("color") || id == "faraday2" || id == "leaf5c" || id == "novaairc"
                    || id == "noteair3c" || id == "noteair4c" || id == "noteair5c"
                    || id == "tabultrac" || id == "tabultracpro" || id == "tabxc"
                    || id == "palma2_pro_c" || id == "palma2pro";
        };
        const auto product = QJniObject::getStaticObjectField("android/os/Build", "PRODUCT",
                                                              "Ljava/lang/String;")
                                     .toString();
        colorDisplay = colorPanel(model) || colorPanel(product);
    }
    result.colorDisplay = [colorDisplay] { return colorDisplay; };
    result.colorSchemes = colorDisplay;
    if (boox) {
        result.screenRefreshSupported = refreshAvailable;
        result.strongPageTurnRefreshSupported = refreshAvailable;
    }
    result.softwarePageAnimations = !boox;
    result.animationSupport = [curl = result.softwarePageAnimations] {
        return curl ? PageAnimationSupport::Supported : PageAnimationSupport::Unavailable;
    };
    result.cancelAnimation = [] { };
    result.light = [](QWidget *) { return std::make_unique<Light>(lightValue); };
    result.dictionary = [] {
        return std::make_unique<FolderDictionaries>(
                QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                + "/user-folders/dictionaries");
    };
    result.keyboard = [](QWidget *, QWidget *editor) { return std::make_unique<Keyboard>(editor); };
    result.presentation = [](QWidget *) { return std::make_unique<Presentation>(); };
    return result;
}
} // namespace kobalt::android
