# Kindle compatibility

Kobalt for Kindle is experimental. The table lists supported models and their known compatible firmware versions. Compatibility with other firmware versions is uncertain.

| Kindle model | Firmware |
| --- | --- |
| Basic (2019) | 5.18.1.1.1 |
| Basic (2022) | 5.19.2 |
| Basic (2024) | 5.18.5.0.1 |
| Paperwhite 2 (6th generation) | 5.12.2.2 |
| Paperwhite 3 (7th generation) | 5.16.2.1.1 |
| Paperwhite 4 (10th generation) | 5.18.1.1.1 |
| Paperwhite 5 (11th generation), including Signature Edition | 5.19.2 |
| Paperwhite 6 (12th generation), including Signature Edition | 5.20.1 |
| Oasis 2 (9th generation) | 5.16.2.1.1 |
| Oasis 3 (10th generation) | 5.18.2.1.1 |
| Scribe (2022 and 2024) | 5.20.2 |
| Scribe 3 and Scribe Colorsoft | 5.20.2 |
| Colorsoft (1st generation), standard and Signature Edition | 5.20.2 |

Kobalt requires a jailbroken Kindle with the device passcode disabled. To open Kobalt from the stock Library, your jailbreak setup must support scriptlets. You can also use a compatible extension launcher.

On Scribe models, use finger touch to read and navigate. Kobalt does not support pen input. Page-turn animations are unavailable on Scribe 3 and Scribe Colorsoft.

## Implementation notes

- **Model and runtime.** In `platforms/kindle/launcher/check-model.sh`, each supported model code maps to a runtime and display profile. Paperwhite 2 uses characters 3 and 4 of its legacy serial number. Both Paperwhite 2 and 3 use `kindle-softfp`, with profiles `wario212` and `wario300` respectively.
- **Display.** In `platforms/kindle/qpa/framebuffer.cpp`, `Display::open` uses the profile to select the refresh driver and pixel density. Wario, Rex and Zelda all report `mxc_epdc_fb`, but each requires a different update structure. The layouts and size checks are in `platforms/kindle/qpa/framebuffer.h`.
- **Touch.** In `platforms/kindle/qpa/touch_probe.h`, the probe scans input devices for advertised multitouch X and Y axes with usable ranges. It checks slot information only when the device advertises `ABS_MT_SLOT`. Some packet-based drivers answer slot queries even though they do not use slots.

Never add validation records to this guide. They go stale as Kobalt and Kindle firmware change. Recheck compatibility when needed.
