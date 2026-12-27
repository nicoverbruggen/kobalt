# Viewport and orientation checks

Label `viewport`. Build `mac-tests`, then run `ctest --preset mac -L viewport` from the repository root. `ctest --preset mac -N -L viewport` lists its tests.

These checks cover manual and sensor orientation, orientation handoff at sleep and close, viewport changes, alternate layouts when rotating, full-width panels, safe areas and the Kobo touch-rotation guard.

`lifecycle.settingsOrientationHandoff` uses the production sensor adapter and Settings close cell. It checks that Settings holds a turn until dismissal, that closing Settings hides the reading controls and delivers the queued turn without another sample, and that portrait and landscape locks still reject the other axis. It also checks inverted landscape with a landscape lock. This check requires `KOBALT_DESKTOP_SENSORS=ON`.

`lifecycle.rotationRoundTripKeepsReadingResponsive` sends a return-to-portrait sensor reading while landscape reflow is held on the engine worker. It checks both landscape directions, one and two columns, delivery after reflow, the saved position and page input after the return. It requires `KOBALT_DESKTOP_SENSORS=ON` and does not reproduce firmware or physical sensor timing.

`lifecycle.exactRotationLock` uses the Layout controls to check that the lock cancels pending sensor turns, saves the exact direction separately from the rotation mode, and resumes the chosen mode when unlocked. Set `KOBALT_TEST_ROTATION_CAPTURE` to an existing output directory to capture the Layout panel with the lock available and selected. The sensor-enabled `platform.reader-orientation` check also covers restoring an exact lock after sleep and on reopen.

## Sensors

Desktop builds are sensorless by default. Configure with `KOBALT_DESKTOP_SENSORS=ON` and a matching prepared Qt Sensors module to add the sensor checks: `platform.reader-orientation` then keeps the production debounce and checks sensor delivery behind the PIN screen, and `lifecycle.sleepRequestFreezesOrientationBeforeHandoff` and `lifecycle.closePublishesHeldOrientationBeforeBackgroundPaint` are registered. These sensor checks stay outside the fast lane.

## Focused runs and captures

The transition gallery holds the engine worker and triggers the one-second timer to capture the slow rotation placeholder. The capture does not measure layout time.

Build `kobalt-alternate-layout-tests`, then run `ctest --preset mac -R '^engine.alternate-layout$'` for the alternate-layout check alone. It also rotates a Hybrid book after the whole book is shown, and checks that the return to each viewport stays in the whole book and lays out nothing. Set `KOBALT_VIEWPORT_VIDEO` to an absolute output directory when you run `desktop.viewportChanges` to capture timestamped PNG frames of the headless desktop window. The recording uses real render timing, and the held-worker check runs after the recording ends.

## Touch rotation

`model.touch-rotation` compiles the production Qt5 input adapter against native Qt, without rebuilding the reader. Its device guard rejects the Clara HD, including firmware 4.38.23828, and keeps the correction for the Clara BW and Clara Colour. Unaffected devices keep the native transform in all four orientations. The check does not exercise a physical touch controller.

## Android emulator

Check portrait and landscape with and without a camera cutout. Rotate with Settings and a choice dialog open, then return to portrait. The reader must still fill its canvas in physical pixels after Qt delivers its screen-size events. Compare the Library and reader side insets after you close a book.

With a book open, increase Display size in Android settings and immediately return to the book. Check the right edge of the text and both footer labels before and after the first rotation. Turn a page and return to the Library. Repeat with a smaller Display size. The page and Library must fill the available space without clipping.

On Android 9 or 10, open Type Tester through the document picker. The loading screen must give way to a rendered page and log `Kobalt frame ready`. Turn a page, return to the Library with Back, and reopen the book. Press Volume Down as soon as the log reports the frame ready. Check that the page advances once and stays there. With diagnostics enabled, check that the hidden bars do not shrink the viewport after the turn. Repeat in landscape and at a tablet size. Check a current Android version too.

On Android 11 or newer, enable three-button navigation and cold-start Kobalt with Type Tester already in the Library. Open the book. After `Kobalt frame ready`, check the `statusBars` and `navigationBars` sources separately in `adb shell dumpsys window displays`. Both must stay hidden after the loading screen is freed. Change brightness with a left-edge swipe and check both bars again. Return to the Library with Back and verify both bars are visible. Reopen the book and verify the saved brightness returns with both bars hidden. To check the time limit for bars that stay visible, put Kobalt in split-screen with another app and open a book. The book must open within about 1.5 seconds after its first page is ready, and `adb logcat` must show `Kobalt system bars still visible; opening with current geometry`. The text must stay clear of the visible bars.

## Limits

These controlled checks do not establish physical Kobo or Android behavior, device latency, storage behavior or e-ink refresh quality.
