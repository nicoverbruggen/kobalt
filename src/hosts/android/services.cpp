#include "annotation_export.h"
#include "app/reader/annotations/annotation_exporter.h"
#include "services.h"
#include "update_url.h"
#include "updates.h"
#include "dictionaries/stardict.h"
#include "platform/api/keyboard_state.h"
#include "platform/api/reader_root.h"
#include <QStandardPaths>
#include "runtime.h"
#include "light.h"
#include "ui/style/fonts.h"
#include <QCoreApplication>
#include <QGuiApplication>
#include <QInputMethod>
#include <QDesktopServices>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPointer>
#include <QJniObject>
#include <QJsonDocument>

namespace kobalt::android {
namespace {
class Keyboard final : public QObject, public KeyboardController
{
public:
    explicit Keyboard(QWidget *editor) : editor(editor)
    {
        // The editor lives until deleteLater(). Queue updates on the controller
        // so its destruction also drops bounds changes already in the queue.
        connection =
                connect(QGuiApplication::inputMethod(), &QInputMethod::keyboardRectangleChanged,
                        this, &Keyboard::publishBounds);
    }

    ~Keyboard() override
    {
        disconnect(connection);
        if (editor)
            platform::clearWidgetKeyboard(platform::readerRoot(editor), editor);
    }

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
    // Dialogs move their card above the keyboard that Android shows.
    void publishBounds()
    {
        if (!editor)
            return;
        auto *window = platform::readerRoot(editor);
        const auto bounds =
                keyboardBounds(window, QGuiApplication::inputMethod()->keyboardRectangle(),
                               window->devicePixelRatioF());
        if (bounds.isEmpty() || !editor->hasFocus())
            platform::clearWidgetKeyboard(window, editor);
        else
            platform::publishWidgetKeyboard(window, editor, {}, bounds);
    }

    QPointer<QWidget> editor;
    QMetaObject::Connection connection;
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
    result.integrations.annotationExporter = [](QWidget *reader) {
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
    result.hardware.deviceName =
            model.startsWith(maker, Qt::CaseInsensitive) ? model : (maker + " " + model).trimmed();
    if (result.hardware.deviceName.isEmpty())
        result.hardware.deviceName = QStringLiteral("Android");
    if (nightlyBaseUrl[0]) {
        result.integrations.checkForUpdate = checkAndroidUpdate;
        result.integrations.updateWifiConnected = [] {
            return bool(QNativeInterface::QAndroidApplication::context().callMethod<jboolean>(
                    "updateWifiConnected"));
        };
    }
    result.display.systemRotation = true;
    result.integrations.showNativeReaderOptions = false;
    result.integrations.browserAvailable = [] { return true; };
    result.integrations.openBrowser = [](const QUrl &url, QWidget *, BrowserMode) {
        return url.isValid() && !url.host().isEmpty()
                && (url.scheme() == "http" || url.scheme() == "https")
                && QDesktopServices::openUrl(url);
    };
    result.lifecycle.clock = [] {
        const QJniObject context = QNativeInterface::QAndroidApplication::context();
        return context.callMethod<QString>("clockText");
    };
    result.hardware.battery = [] {
        const auto value = battery();
        return BatteryStatus{ value.percent, value.charging };
    };
    const int buttons = volumeButtons();
    result.hardware.pageButtons = [buttons] { return buttons != 0; };
    result.hardware.buttonControls = [buttons] { return pageButtons::volume(buttons); };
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
    result.integrations.deferKosync = [](const QJsonObject &job) {
        const auto text = QString::fromUtf8(QJsonDocument(job).toJson(QJsonDocument::Compact));
        QJniObject::callStaticMethod<void>(
                "org/kobalt/android/KosyncWork", "enqueue",
                "(Landroid/content/Context;Ljava/lang/String;)V",
                QNativeInterface::QAndroidApplication::context().object(),
                QJniObject::fromString(text).object<jstring>());
    };
    result.lifecycle.suspended = [] {
        return QGuiApplication::applicationState() != Qt::ApplicationActive;
    };
    result.hardware.lightAvailable = [] { return lightAvailable(); };
    result.display.textScale = [] {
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
    result.display.colorDisplay = [colorDisplay] { return colorDisplay; };
    result.display.colorSchemes = colorDisplay;
    if (boox) {
        result.display.screenRefreshSupported = refreshAvailable;
        result.display.strongPageTurnRefreshSupported = refreshAvailable;
    }
    result.display.softwarePageAnimations = !boox;
    result.display.animationSupport = [curl = result.display.softwarePageAnimations] {
        return curl ? PageAnimationSupport::Supported : PageAnimationSupport::Unavailable;
    };
    result.display.cancelAnimation = [] { };
    result.hardware.light = [](QWidget *) { return std::make_unique<Light>(lightValue); };
    result.integrations.dictionary = [] {
        return std::make_unique<FolderDictionaries>(
                QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                + "/user-folders/dictionaries");
    };
    result.integrations.keyboard = [](QWidget *, QWidget *editor) {
        return std::make_unique<Keyboard>(editor);
    };
    result.display.presentation = [](QWidget *) { return std::make_unique<Presentation>(); };
    return result;
}
} // namespace kobalt::android
