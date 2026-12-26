# Nickel views and display

This document describes how Nickel, Kobo's reading application, builds its screen: its window, its view stack, the controllers that push views, the bars, dialogs and power views, and how a window's pixels reach the panel. It is a reference for code that runs inside Nickel, such as Kobalt's Kobo package or another mod. It describes Nickel and Kobo's Qt platform plugin (`libkobo.so`), not Kobalt's own design.

The facts come from disassembly of `libnickel.so.1.0.0` and `libkobo.so`, from probe plugins that logged widget events inside a running Nickel, and from measurements on a Clara BW and a Clara Colour. Each section names the firmware it applies to:

| Name | Firmware | Qt |
| --- | --- | --- |
| fw4 | 4.46.23852 | 5.2.1 |
| fw6 | 6.0.279225 | 6.5.2 |

Addresses are offsets in those builds and change with every firmware. Symbol names are stable across them. Update this document when a later firmware behaves differently, and name that firmware.

## One window

- Nickel has one top-level window, `MainWindowView` (`MainWindowView` → `AbstractMainWindow` → `QMainWindow`). Everything the user sees is a child widget inside it, including the reader, dialogs, the sleep and power-off screens, the USB screens and the browser.
- Nothing in Nickel uses Qt modality. `QApplication::activeModalWidget()` is empty while a Nickel dialog shows.
- `MainWindowView` has these direct children:
  - An unnamed central `QWidget` with a `QVBoxLayout`. It holds the view stack and the nav footer, `MainNavView`.
  - `StatusBarView`, at the top. It overlaps the top of the central widget.
  - Overlays that Nickel adds later: `ConfirmationDialog`, `PinCodeInputDialog`, and `SelectionHandle` widgets while text is selected.
- The view stack is a `QStackedWidget` on fw4. On fw6 it is a plain `QWidget` with a `QStackedLayout` in `StackOne` mode.
- `MainNavView` holds the `MainNavButton`s `booksButton`, `activityButton` and `moreButton`. When a full-screen view is current, the stack grows to the full window height and the nav footer is hidden.
- Some hidden top-level widgets exist, such as `SyncMenuView`, `NotificationPopup` and a `QTextEdit`. On fw6, `MainWindowWidgetsGroup` is an accessibility navigation group. Toasts (`N3ToastView`), the keyboard and fw6 popups are small top-level windows. They are the only other windows Nickel shows.
- Nickel creates a view without a parent and reparents it into the stack when it pushes it.

## The view stack

The stack is a real history. The library stays at index 0. For example, More > Settings gives `[library, MoreView, N3Dialog]`.

- Nickel calls `pushView` and `popView` only from `MainWindowController::push` and `MainWindowController::pop`. Every page in the stack, `ReadingView` included, is pushed through an `AbstractController`. There is no second mechanism for Nickel's own full-screen views.
- A popped page is deleted. `popView(QWidget *page)` calls `page->setVisible(false)`, then `page->deleteLater()`, then removes the page from the stack.
- `pushView(QWidget *page)` closes open touch menus, adds the page and makes it current. It does not change the bars. Before the switch, it saves the current bar state onto the view it covers, when that view lacks the bar properties (see [Status bar and nav footer](#status-bar-and-nav-footer)), so the bar returns as it was when the page goes.
- A tab tap from a page other than the first emits `aboutToClear(PermissionRequest*)`, pops the current page and pushes the tab's view. Tapping My Books from More only pops `MoreView`.
- USB connect and unplug clear the stack. Unplug also deletes and recreates `MainNavView`, its buttons and the library view. Anything a mod added to the nav bar or the library view is lost then.

### MainWindowController

`MainWindowController` is a `QObject` singleton (`MainWindowController::sharedInstance()`).

| Member | Kind | What it does |
| --- | --- | --- |
| `aboutToClear(PermissionRequest*)` | Signal | Emitted before a clear: tab switch, USB connect and unplug |
| `push(AbstractController*, bool)` | Method | Pushes a controller's view; see below |
| `pop(AbstractController*)` | Method | Pops a controller; see below |
| `show(AbstractController*)` | Method | Pops the top controller, then pushes the new one, inside one `ScopedMainWindowHide`. Nickel opens books this way |
| `pushView(QWidget*)`, `popView(QWidget*)` | Methods | Low-level page add and remove, called only by `push` and `pop` |
| `topController()`, `currentView()`, `firstView()`, `peekUnderneathCurrentView()` | Methods | Stack queries |
| `prepareView(AbstractController*)`, `unprepareView(AbstractController*, bool)` | Methods | Set up and tear down a controller's bars and callbacks |
| `updateNavFooter(AbstractController*)`, `showStatusBarAsNecessary(QWidget*)`, `updateOrientationMask(AbstractController*)` | Methods | The bar and orientation steps of `prepareView` |
| `popToFirstView()`, `clear(...)` (3 overloads) | Slots | Clear the stack |
| `closeActiveDialogs()`, `closeActiveN3Dialogs()`, `closeActiveTouchMenus()`, `closeActiveWebStoreControllers()` | Slots | Close open dialogs and menus |
| `registerFloatingWidget(QWidget*)` | Method | Probably used for widgets such as `SelectionHandle`; not traced |

fw6 adds `goToMyBooks`, `controllerSize`, `updateNavDataFromCurrent`, `updateNavDataFromWidget`, `handleAccessibilityClose`, and debug log lines for `pushView` and `popView`.

Mangled names that a mod resolves with `dlsym`:

| Function | Symbol |
| --- | --- |
| `sharedInstance()` | `_ZN20MainWindowController14sharedInstanceEv` |
| `push(AbstractController*, bool)` | `_ZN20MainWindowController4pushEP18AbstractControllerb` |
| `pop(AbstractController*)` | `_ZN20MainWindowController3popEP18AbstractController` |
| `pushView(QWidget*)` | `_ZN20MainWindowController8pushViewEP7QWidget` |
| `popView(QWidget*)` | `_ZN20MainWindowController7popViewEP7QWidget` |
| `currentView() const` | `_ZNK20MainWindowController11currentViewEv` |
| `showStatusBarAsNecessary(QWidget*)` | `_ZN20MainWindowController24showStatusBarAsNecessaryEP7QWidget` |

### Push and pop

`push(c, flag)` runs these steps:

1. `__dynamic_cast` of `c` to `QObject`. The controller must be a `QObject` as well as an `AbstractController`; `pop` logs "Controller is not a QObject" otherwise.
2. `unprepareView(topController(), flag)`.
3. Append a `QPointer<QObject>` to the controller list and connect the controller's `destroyed` signal.
4. `pushView(viewOf(c))` and `prepareView(c)`. fw4 pushes first and then prepares. fw6 prepares first and then pushes.

`pop(c)` runs these steps:

1. If `c` is the top controller, `unprepareView(c, false)`. Otherwise `c->viewWillBeDestroyed()`.
2. Disconnect and remove `c` from the list.
3. `popView(viewOf(c))`, which hides the view and deletes it later.
4. `prepareView(topController())`. This is how the bars return after a close: Nickel prepares the controller underneath again.

Nickel deletes the controller after a pop. A controller that a mod pushed is destroyed with its view, so the mod must hold it in a `QPointer` and must not delete it. The exception is `NickelPage::retire()`: it cancels the deletion of the view and then deletes the controller itself.

`prepareView(c)` returns at once while a `ScopedMainWindowHide` is active. Otherwise it runs:

1. `updateOrientationMask(c)`.
2. `updateNavFooter(c)`.
3. `c->viewWillAppear()`.
4. `showStatusBarAsNecessary(viewOf(c))`.
5. Show the stack container.

`unprepareView(c, flag)` calls `c->viewWillDisappear()` when `flag` is false, then hides the stack container. It does not change the bars.

`ScopedMainWindowHide` is a nesting counter. The outermost constructor calls `unprepareView(topController())` and the outermost destructor calls `prepareView(topController())`. `show(c)` uses it, so the bars are set once, when the scope ends.

`viewOf(c)` uses the `DialogController` view for a dialog controller. Otherwise it reads `c->m_view`. If that is empty, it calls `ensureViewLoaded`, which calls the controller's pure virtual function to create the view, and reparents the controller onto the view.

### AbstractController

`AbstractController` is not a `QObject`. It has the same layout on fw4 and fw6: 12 bytes, a vtable pointer, then `QPointer<QWidget> m_view`.

| Vtable offset | Function | Default |
| --- | --- | --- |
| `+0x0`, `+0x4` | Destructors | |
| `+0x8` | `QSize size()` | `QSize(-1, -1)`, returned through a hidden pointer |
| `+0xc` | `void viewWillAppear()` | Empty |
| `+0x10` | `void viewWillDisappear()` | Empty |
| `+0x14` | `void viewWillBeDestroyed()` | Empty |
| `+0x18` | `int allowedOrientations() const` | 5 |
| `+0x1c` | `int navSection() const` | 0 |
| `+0x20` | Pure virtual that creates the view and sets `m_view` | |

- Nickel's own controllers derive from `AbstractControllerQObject`: `QObject` first, `AbstractController` at offset 8.
- `ensureViewLoaded` calls the `+0x20` function, reads `m_view` itself, and calls `QObject::setParent(controller, view)`. The controller becomes a child of its view, so deleting the view deletes the controller.
- The exports differ between firmwares:

| Symbol | fw4 | fw6 |
| --- | --- | --- |
| Constructors `_ZN18AbstractControllerC1Ev`, `C2Ev` | Exported | Exported |
| Destructors `D0Ev`, `D1Ev`, `D2Ev` | Exported | Exported |
| `size`, `viewWillAppear`, `viewWillDisappear`, `viewWillBeDestroyed`, `ensureViewLoaded` | Exported | Exported |
| `allowedOrientations`, `navSection` | Exported | Not exported |
| Typeinfo `_ZTI18AbstractController`, vtable `_ZTV18AbstractController` | Exported | Not exported |

- `ReadingController` returns `allowedOrientations()` as its base value with `0xa` added, which is `0xf`, or 5 for audiobooks.

A mod can define its own controller, and Nickel then treats its view like `ReadingView`. This works on fw4 with a Qt 5 plugin and on fw6 with a Qt 6 plugin. Define every virtual function inline, so that no function is the key function:

```cpp
class AbstractController {
public:
    AbstractController() = default;
    virtual ~AbstractController() {}
    virtual QSize size() { return QSize(-1, -1); }
    virtual void viewWillAppear() {}
    virtual void viewWillDisappear() {}
    virtual void viewWillBeDestroyed() {}
    virtual int allowedOrientations() const { return 5; }
    virtual int navSection() const { return 0; }
    virtual void loadView() = 0; // Name chosen here. It must create the view and set m_view
protected:
    QPointer<QWidget> m_view; // The class must stay 12 bytes
};

class PageController : public QObject, public AbstractController { /* ... */ };
```

- With inline virtual functions, the plugin emits its own weak `_ZTI18AbstractController`. libstdc++ compares typeinfo by name, so `push`'s `__dynamic_cast` accepts the plugin's class and finds the `QObject` at offset 8.
- Nickel's constructor only stores the vtable pointer and clears `m_view`, on fw4 and fw6, so a default constructor matches it and the plugin needs no symbol from libnickel for the class.
- If one virtual function is declared but not defined, it becomes the key function and the plugin references libnickel's typeinfo. That works on fw4, but on fw6 the plugin then fails to load, because fw6 does not export the typeinfo.
- On fw6, `push` calls `viewWillAppear` before `loadView`, so the view does not exist yet in that first `viewWillAppear`. On fw4, `loadView` runs first.
- Nickel deletes the controller with its view. Hold the controller in a `QPointer`, never delete it after a pop that also deletes the view, and keep the `destroyed` handlers of the view and its children small: the widget tree is half destroyed when they run.
- The meaning of `push`'s `bool` argument is not known. `false` works.

## Status bar and nav footer

- Nickel changes the status bar only in `prepareView`, through `showStatusBarAsNecessary(view)`. It reads the view's properties `showTitle`, `showIndicators` and `showStatusBottomLine` and calls `updateStatusBarWithSettings`. When all three are false, the status bar is hidden.
- `updateNavFooter(c)` calls `c->navSection()`. 0 hides the nav footer. Any other value shows it and calls `MainNavController::setActiveSection` with that value. It dereferences `c`, so it needs a real controller.
- `setActiveSection` marks each tab active when the value is its section and inactive otherwise, on fw4 and fw6: 1 Home, 2 My Books, 3 Notebooks, 4 Activity, 5 Discover, 6 More. It does nothing else with the value. A mod's page that returns 7 keeps the nav footer with no tab of Nickel's marked, and can mark its own tab after `prepareView`.
- A page added with `pushView` alone keeps both bars: it gets the window height minus the nav footer. `showStatusBarAsNecessary` can hide the status bar for such a page, but nothing can hide the nav footer without a controller, and Nickel does not restore the bars when the page goes away.
- A controller with `navSection()` returning 0 and a view with the three properties set to false gets a full-screen page, exactly like `ReadingView`. `pop` brings the bars back for the view underneath.
- A controller with a nonzero `navSection()` gets the nav footer. For the status bar, its view needs the three properties too: without them `prepareView` hides the status bar. A page that should keep the bar as it is, as a tab's page, can copy the three properties from `currentView()` before the push.

## Nickel's reader

- On 4.46.23852 and 6.1.286258, `ReadingController::setVolume` posts a `CPUAllocationEvent` to the application. The controller posts `-1` for the same context on destruction. The CPU allocator manages requests by context. Releasing one request leaves other clients' requests in place.
  - On 4.38.23852 and 4.46.23852, the reader requests three cores for a book with the stylus enabled and one otherwise. The ARM event occupies 20 bytes and takes a context and a count (4.46.23852 at `0xf91fe0`, release at `0xf909fc`).
  - On 6.1.286258, the ARM event occupies 36 bytes. The reader requests three cores. Both acquisition and release pass governor value `3` and `false` for disabling CPU idle (`0x179e442` and `0x179d746`).
- `ReadingViewMixin::showReaderChapter` creates a `ReadingController` and calls `MainWindowController::show(controller)` when `isLocked()` is false. The stack becomes `[library, ReadingView]`, full height, with both bars hidden.
- The reading menu (`ReadingMenuView`, header and footer) is a page of `ReadingView`'s own `QStackedLayout` in `StackAll` mode. It is not a window.
- First-use hints are `ConfirmationDialog` children of `MainWindowView`.
- Back to My Books is `ReadingController::goBack`, which is `pop(this)`. `ReadingView` is destroyed and the bars return.

## Dialogs

- `ConfirmationDialog` derives from `Dialog`, `QDialog` and `QWidget`. It is a child widget of `MainWindowView` with `Qt::FramelessWindowHint` and type `Qt::Widget`, so it is not a window. Its `windowModality` and `isModal` are set but have no effect. It covers the whole window, draws only its centred frame, has `WA_DeleteOnClose` and is destroyed when closed.
- `N3Dialog` (Settings, Search, PIN setup, the browser) is a plain `QWidget` page, pushed through a controller.
- `PinCodeInputDialog` is a child of `MainWindowView`.
- Sync errors such as "Sync failed" are full-screen `ConfirmationDialog` children.

## Sleep, wake and PIN

On fw4 and fw6:

1. `N3PowerWorkflowManager` emits `aboutToShowSleep(PermissionRequest*)`, then `aboutToSleep()`.
2. Nickel hides the current page and pushes a power view (`BookCoverDragonPowerView`, `FramedDragonPowerView`, `DefaultColorDragonPowerView` or `DragonPowerView`, all built on `AbstractPowerView`). The bars are hidden.
3. fw4 emits `aboutToKillWifiOnSleep` about 20 seconds later. fw6 also emits `aboutToKillBluetoothOnSleep`.
4. On wake, Nickel emits `resumingFromSleep()`, removes the power view and shows the previous page again. `resumedFromSleep()` follows about 1.5 seconds later.

- The page under the power view stays alive and is current again after wake.
- A controller's view gets `viewWillDisappear` at sleep and `viewWillAppear` at wake, on fw4 and fw6. `viewWillBeDestroyed` is not called, and the bars stay hidden after wake.
- `currentView()` can lag: just after the power view is pushed it can still return the previous page. Do not use `currentView()` alone to follow these changes.
- With a PIN set, `PinCodeInputDialog` appears over the power view at wake. After the correct PIN, the dialog hides, the power view is removed and `resumedFromSleep()` is emitted. fw4 emits it twice.
- `AbstractPowerView` has signals `unlock()` and `unlockTimeout()`.
- Nickel can request standby a few seconds after the last input in the library or reader on firmware 4.38.23852, 4.46.23852 and 6.x. This is separate from showing the sleep view. A request alone does not establish that the device entered suspend. GUI timers stop during suspend.

## Power-off and low battery

- `N3PowerWorkflowManager::powerOff(false)` pushes a power view (`BookCoverDragonPowerView` with "Powered off", or `IconPowerView`) and emits `aboutToPowerOff()` about 70 to 170 ms later. The process then ends. The page underneath is still alive until the process ends.
- `showBatteryLowView()` pushes a `DragonQuiltedView` ("Please charge your eReader") over the current page. The page underneath is hidden, not deleted.

## USB

1. `PlugWorkflowManager::plugged()` records the charging event and emits `usbPlugPermissionRequest` and `connectConfirmationPermissionRequest`. If no listener refuses, it calls `doPluggedConnection()`, which calls `reject()` on every visible top-level dialog and shows the prompt. With a cable at startup, this happens before Kobalt’s coordinator exists. Disassembly of 4.46.23852 and five firmware 5 and 6 builds shows the same order.
2. The "Computer detected" `ConfirmationDialog` shows over the current page. The page stays current.
3. Connect emits `aboutToConnect`, then `aboutToClear`, then pushes the connected screen, a full-screen `DragonQuiltedView`.
4. Unplug emits `aboutToUnplug`, then `aboutToClear` twice, rebuilds the nav footer and the library, then emits `doneProcessing`.

- A page pushed through a controller is cleared at Connect, on fw4 and fw6. Right after `aboutToClear`, within a millisecond, the controller gets `viewWillDisappear` and `viewWillBeDestroyed`, then the page and the controller are destroyed. Unplug then shows the library.
- A page added with `pushView` alone is never deleted by a clear. Connect only hides it. After unplug it is left hidden at stack index 0, under the new library. A tab tap also only hides it. Use a controller.
- `aboutToClear` always fires before Nickel hides or removes anything.

## Rotation

- `MainWindowView::setupGeometry` sets the geometry of the window and the stack container from `QApplication::desktop()` and activates the layout. The current page follows because it is a layout child.
- `prepareView` calls `updateOrientationMask(c)`, which combines `c->allowedOrientations()` with the locked-orientation setting and updates the rotate icon. A page without a controller keeps the mask of the controller before it.
- On a fw4 Libra Colour, a controller page followed all four orientations, matching the panel size each time.

## Touch input

- On fw4, a touch goes to Nickel's window while that window is Qt's active window. When Qt has no active window, the touch goes to Qt's focus window instead, also when that window is hidden and does not contain the touch point.
- A widget embedded in a `QGraphicsScene` through a `QGraphicsProxyWidget` has a hidden native window of its own. Touching a widget in the scene makes that window Qt's focus window.
- So when a mod's page hides a widget that had the focus, Qt can be left without an active window, and the next touches go to the hidden window of a scene widget. Nickel's dialogs then miss every tap. Make Nickel's window active again with `activateWindow()` when Qt has no active window.
- fw6 delivered the same touches to Nickel's window.

## How pixels reach the panel

### The window's backing store format

`libkobo.so` chooses the format once, when it creates a window's backing store:

- `KoboIntegration::createPlatformBackingStore` reads the screen's format and passes it to `KoboFrameBufferBackingStore(QWindow*, QImage::Format)`.
  - fw4 uses `AbstractKoboScreen::imageFormat()`, a depth table: 32 bits per pixel gives `RGB32`.
  - fw6 uses `KoboScreenMTK::format()`, which returns the device configuration's `colorFormat`: `RGBA8888` on Kaleido colour panels (Clara Colour, Libra Colour), `RGB32` on Carta (Clara BW, Elipsa 2E).
- The constructor (fw4 `0x16cc0`, fw6 `0x12ac4`) applies one rule. If the window's geometry equals `QScreen::size()`, the window keeps the screen format. Otherwise `RGB32` becomes `ARGB32` and `RGBX8888` or `RGBA8888` becomes `RGBA8888`, so the window can have transparent pixels.
- `resize()` allocates again with the same format, for example at rotation.
- Window flags and `WA_TranslucentBackground` play no part.

`MainWindowView` is screen-sized when its store is created, so it gets the screen format:

| Device | Firmware | Screen | `MainWindowView` store |
| --- | --- | --- | --- |
| Clara BW | fw4 | 1072x1448, `RGB32` | `RGB32` (measured) |
| Clara Colour | fw6 | 1072x1448, `RGBA8888` | `RGBA8888` (measured) |

The MediaTek framebuffer on a Clara BW and a Clara Colour reports `virtual_size` 1072x1448, rotate 3, 32 bits per pixel, stride 4288 and driver `hwtcon` while Nickel runs. The rotate value that means portrait comes from `screenOrientationToFramebuffer` in libkobo: 3 on the Clara models, 1 on the Libra Colour, Tolino Vision Color and Elipsa 2E.

### Drawing cost

`RGB32` into `RGB32` is a plain copy. Painting into a straight-alpha store (`ARGB32` or `RGBA8888`) makes Qt convert every pixel.

| Measurement | Result |
| --- | --- |
| Full-screen `RGB32` paint into `RGB32`, Clara BW, fw4 | About 3 ms |
| Any full-screen paint into `ARGB32`, Clara BW, fw4 | 245 to 370 ms |
| Nickel's own page turn, `RGBA8888` store, Clara Colour, fw6 | Median 65 ms, 7 turns |
| The same page turn with the store made `RGBA8888_Premultiplied`, Clara Colour, fw6 | Median 25 ms, 5 turns |

On fw4 Nickel's window is `RGB32`, so its paints are fast. On fw6 Kaleido panels, Nickel's own painting pays for straight alpha. Changing Nickel's store format is possible but changes how Nickel's window is composited; see the next section.

### Compositing

- fw4 (MediaTek, i.MX and Allwinner): the screen image wraps the framebuffer itself. For each dirty rectangle, the compositor finds the topmost visible window that contains it and draws that window and every window above it with `QPainter::drawImage` in `SourceOver` mode, or `RasterOp_NotSource` when the screen's `invert` property is set. It never clears first, so transparent pixels show what the framebuffer held before. Only small top-level windows such as toasts and the keyboard rely on this.
- fw6 (MediaTek): stock Qt's `QFbScreen::doRedraw` fills each dirty rectangle and draws every window bottom-up in `Source` mode into the screen image. `KoboScreen::doRedraw` then draws the screen image over the framebuffer in `SourceOver` mode. On Kaleido the window's alpha survives into the second step. On Carta the screen image is `RGB32` and the alpha is dropped.
- The blit functions only issue ioctls: `hwtcon` on MediaTek, `MXCFB_SEND_UPDATE` on i.MX, `Disp::flush` on Allwinner. Grey conversion, colour filter processing and hardware dithering happen in the kernel or the panel.
- On 4.38.23852, 4.46.23852 and 6.1.286258, the stock image viewer requests ordered dithering in `ImageView::paintEvent`. `PanningViewMixin` also requests it on entry to and exit from animation mode. The firmware widget attribute is 149 on Qt 5 and 181 on Qt 6. Both map to bit 21. The Qt 5 SDK enum predates two waveform entries.
- In `ReadingView::eventFilter`, 4.38.23852 checks for image-only content before applying the high quality dithering setting. On 4.46.23852 and 6.1.286258, `renderHybrid` gives text and image rectangles different automatic waveforms. Neither waveform sets the ordered dithering bit by itself.
- When Nickel defers a redraw, `libkobo` can combine dirty rectangles from several flushes into one `QRegion`. At redraw it submits each rectangle of the resulting region separately. If a text update ends partway down an aligned image, the remaining dithered strip can have a height that is no longer a multiple of 8.
- On a Libra 2 with 4.38.23852, a dithered i.MX6SLL update of 127 × 85 pixels appeared 3 pixels too high. The same update without dithering, or rounded out to 136 × 88 pixels, appeared in the right place. Kobalt rounds the final dithered rectangles out to 8-pixel blocks within the framebuffer.
- To verify alignment, refresh an image and adjacent text in the same redraw. Check each final `MXCFB_SEND_UPDATE` ioctl for the rectangle and `dither_mode`. A trace of the original flushes misses any splits made during redraw.
- On the Clara Colour with 6.1.286258, `hwtcon` passes the last column of the update to the colour renderer as the right boundary. The renderer stops before that column. With `EINK_NORMAL`, both 127 × 85 and aligned 128 × 88 updates left the last column unchanged, with and without dithering. Kobalt extends colour updates one pixel to the right. At the right edge of the screen there is no room to extend the update, so the last column can stay unchanged. The greyscale path (`HWTCON_FLAG_CFA_SKIP`) does not need the extra column.
- Nickel enables hardware dithering on MediaTek and i.MX6SLL. The Nia uses i.MX6ULL. On 4.38.23852, the sleep view can set Kobo's Qt 5 `QPainter::Dithering` hint when hardware dithering is unavailable. Qt 6.5 on 6.1.286258 lacks that hint.
- On fw4 MediaTek colour, `KoboScreenMTK::fbIsGray` runs `QImage::isGrayscale` on the store of the window that most recently began painting, to choose the waveform. Kobo added `isGrayscale(QRect, int, int)`. It compares red, green and blue only and never reads alpha.
- On 6.1.286258, `KoboScreenMTK::initHwtcon` passes automatic image and text requests to `handleAutoWfm`. On colour hardware, `fbIsGray` checks the supplied image with `QImage::isGrayscale(rect, 10, 2)`. Light Auto Text chooses waveform 4 for gray and 11 for colour. Auto Image chooses 2 for gray in light mode, 8 for gray in dark mode and 10 for colour in both modes. Dark Auto Text uses 9 without a pixel check. Explicit waveform requests bypass this choice.
- `beginPaint` clears the dirty rectangle with `CompositionMode_Clear` before Qt paints.
- Nickel never reads backing store pixels. `ReadingView::eventFilter` uses the store only to pass hybrid blit rectangles through `IKoboBackingStoreEx`. Screenshots use `QScreen::grabWindow`, which reads the screen image.
