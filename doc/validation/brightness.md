# Brightness checks

Label `brightness`. Build `mac-tests`, then run `ctest --preset mac -L brightness` from `platforms/desktop/`. `ctest --preset mac -N -L brightness` lists its tests.

These checks cover the brightness and warmth gestures, light feedback, saved light levels and the Light panel. Quick brightness and warmth swipes keep the final percentage visible for at least 1.5 seconds. Updates during a swipe still wait for a 150 ms pause. The desktop checks drive the production reader callbacks with a controlled light service. The feedback test checks the timer interval, cancellation and rearming directly, without short sleeps between inputs. It still waits for the notice to appear and measures its minimum display time after a quick swipe. The Light shortcut for dark mode is in [Settings and controls](settings.md).

These native checks do not verify firmware light persistence or physical e-ink refresh.

The Light panel keeps compact described-row padding so its controls fit between the toolbar and navigation in phone landscape. The dark-mode shortcut gallery check verifies the panel bounds and complete control visibility.

`model.android-light` exercises Android light command routing. The Android Gradle unit tests cover brightness and warmth state. The desktop Android brightness gallery shows the Light panel and Controls settings with simulated Android capabilities.

To validate the tint on Android, open a book on an LCD or OLED device. Change the Warmth slider and swipe the right edge, then cancel a swipe. Change brightness and enable Follow system brightness with warmth applied. Return to the Library, reopen the book, and repeat after a cold start. Check a rotated page and dark mode. Confirm that the Library and system UI use their normal colours, and check BOOX separately for its native frontlight and refresh.
