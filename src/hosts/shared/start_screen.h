#pragma once
#include "platform/api/reader_update.h"
#include "app/reader_interface.h"
#include "app/library/transfer_action.h"
#include "platform/api/keyboard_controller.h"
#include <QGraphicsItem>
#include <QHash>
#include <QJsonValue>
#include <QPointer>
#include <QStackedWidget>
#include <functional>

namespace kobalt {
class ReaderLifecycleController;
class DictionaryManager;
struct EngineFontInputs;
enum class OpeningStage;
} // namespace kobalt

namespace kobalt {
namespace library {
class LibraryView;
class Store;
} // namespace library
} // namespace kobalt

namespace kobalt {
namespace storage {
class RecordWriter;
}
} // namespace kobalt

namespace kobalt {
namespace shell {
class WidgetCanvas;

// Qt-only library and book-opening UI. The host supplies document and folder
// picking, file access and exit.
class StartScreen final : public QStackedWidget
{
    Q_OBJECT
public:
    enum class InitialPage { Library, Book };
    // `textScale` reports the platform's text size setting, where 1 is
    // standard. The library takes it when it is built and whenever it is shown.
    StartScreen(PresentationFactory presentation, library::Store &store,
                std::function<qreal()> textScale = {}, QWidget *parent = nullptr,
                QString fixedBookFolder = {},
                QGraphicsItem::CacheMode proxyCache = QGraphicsItem::DeviceCoordinateCache,
                QStringList providerIds = {}, InitialPage initial = InitialPage::Library);
    ~StartScreen() override;
    // Splash shows only the logo immediately. With HeldFrame the host keeps
    // the previous frame until the loader or the next book is ready.
    enum class Origin { Direct, Library, HeldFrame, Splash };
    // Hosts with pending work outside the controller also cancel that work.
    void bindOpening(ReaderLifecycleController &controller, std::function<void()> cancel = {});
    void showOpening(const QString &bookKey = {}, Origin origin = Origin::Direct);

    QImage openingThumbnail() const { return thumbnail; }

    // A visible Library can stay on screen while the engine starts. Direct
    // launches need a first frame before the reader takes over.
    void whenOpeningReady(std::function<void()> callback);
    void releaseOpening();
    void setProgress(int percent, OpeningStage stage);
    void setCover(QImage image);
    void setReopening();
    // Closes the library's topmost layer. False at the root library.
    bool dismissModal();
    void showLibrary();
    bool libraryShown() const;
    void finishSettingsForOpen(std::function<void(bool)> ready);
    // Applies the platform's text size to the interface. A library built at
    // another size is built again, because views read sizes when they are
    // built. The rebuilt library starts on its first page, outside search.
    void applyTextSize();
    void setKeyboardFactory(KeyboardFactory factory);
    void setUpdates(CheckForUpdate check, UpdateChannelPreference preference);
    // Keeps the update choices in the library profile's reader settings and
    // saves them off the GUI thread. An empty check hides the update controls.
    void setUpdates(CheckForUpdate check);
    enum class Destination { Quit, Home };
    void setLibraryRescanAction(std::function<void()> action);
    void setTransferAction(library::TransferAction action);
    void setLibraryExitAction(std::function<void()> action,
                              std::function<void()> openIntegration = {},
                              Destination destination = Destination::Quit);
    // Follows the reader's dark mode and any color scheme supported by the host.
    void applyLibraryTheme(const QJsonObject &preferences, const EngineFontInputs &inputs,
                           bool colorSchemes = false);
    void setReaderPreferences(const QJsonObject &preferences);
    void setDark(bool dark, const QString &palette = {});
    library::LibraryView *library();
    WidgetCanvas *libraryCanvas();

    WidgetCanvas *openingCanvas() const { return openingSurface; }

    // Separate the library from Android's system bars; the reader stays fullscreen.
    void setLibrarySystemBarBorders(bool visible);
    // By default the library fills its canvas at the display's pixel ratio,
    // as on Android. A host that scales the reader itself, like the desktop
    // app, gives the library the same reader size and scale.
    // `topInset` keeps the library below a band the host shows instead, such
    // as a simulated status bar.
    void setLibraryScale(QSize pixels, qreal scale, bool nativePixels, qreal rasterScale,
                         int topInset = 0);
    // An opening error for a book chosen in the library, shown over the library.
    void showLibraryError(const QString &error);
    // Shows what the controller reports as reset, unless a reader already did.
    void showRecoveryNotice();
    // On Android a book opened from the library on its own is Kobalt's copy,
    // which removal deletes. The confirmation says so.
    void setSingleBooksAreCopies(bool value);
    void setResourceFolders(std::function<QStringList()> labels,
                            std::function<void(int, bool)> choose);
signals:
    // Only sent when a delayed loader replaces the shelf or a held frame.
    void openingPresented();
    void openingCancelled();
    // Independent of the Library view, which a text-size change replaces.
    void booksChanged();
    void libraryThemeApplied(bool dark);
    // From the library: open one of its books, add a folder, or open and add
    // a single book.
    void bookRequested(QString key);
    // From My Words: open a library book at a saved position.
    void passageRequested(QString key, QString position, QString fingerprint);
    void addFolderRequested();
    void libraryOpenRequested();
    void removeBookRequested(QString key);
    void markUnreadRequested(QString key);
    void removeFolderRequested(QString key);

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    QString preferencesPath() const;
    void presentOpening();
    bool delayedOpening = false;
    bool layingOut = false;
    bool showOpeningCover = false;
    int openingPercent = 0;
    std::unique_ptr<ReaderOpeningView> opening;
    QImage thumbnail;
    PresentationFactory presentation;
    library::Store &store;
    WidgetCanvas *canvas = nullptr, *openingSurface = nullptr;
    library::LibraryView *view = nullptr;
    std::function<qreal()> textScale;
    const QString fixedBookFolder;
    const QGraphicsItem::CacheMode proxyCache;
    const QStringList providerIds;
    KeyboardFactory keyboard;
    std::function<void()> libraryExitAction, openPocketBookIntegration, libraryRescanAction;
    library::TransferAction transfer;
    Destination exitDestination = Destination::Quit;
    CheckForUpdate updateCheck;
    UpdateChannelPreference updatePreference;

    struct UpdateEdit
    {
        QJsonValue confirmed;
        int pending = 0;
    };

    QHash<QString, UpdateEdit> updateEdits;
    std::unique_ptr<storage::RecordWriter> preferenceWrites;
    std::unique_ptr<DictionaryManager> dictionaryDownloads;
    void saveUpdatePreference(const QString &key, const QJsonValue &value);
    std::function<QStringList()> resourceFolderLabels;
    std::function<void(int, bool)> chooseResourceFolder;
    // The text scale the library was built with.
    qreal builtTextScale = 1;
    // A host can supply settings before the shelf exists. Without a snapshot
    // the Library reads the profile on first use, even if it is empty.
    QJsonObject readerPreferences;
    bool hasReaderPreferences = false, libraryColorSchemes = false;
    bool libraryRepairPending = false;
    bool dark = false, hostScaled = false, singleBooksAreCopies = false;

    struct Scale
    {
        QSize pixels;
        qreal scale = 1, rasterScale = 1;
        bool nativePixels = false;
        int topInset = 0;
    } scale;

    // The controller of the last bindOpening().
    QPointer<ReaderLifecycleController> controller;
    // Says why saved data cannot be used. False without a problem.
    bool showProfileProblem();
    void buildLibrary();
    void fitLibrary();
    void fitOpening();
};
} // namespace shell
} // namespace kobalt
