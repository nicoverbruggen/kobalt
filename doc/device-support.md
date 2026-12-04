# Device support

## Kobo and Tolino

The website selects a build by firmware version. These are the models it recognizes. A model needs compatible firmware even if its name appears here. See [Kobo firmware requirements](installation.md#manual-installation).

| Family | Models |
| --- | --- |
| Touch | Touch A/B, Touch C, Touch 2.0 |
| Mini and Nia | Mini, Nia |
| Glo | Glo, Glo HD |
| Aura | Aura, Aura HD, Aura H2O, Aura Edition 2 (v1 and v2), Aura H2O Edition 2 (v1 and v2), Aura ONE, Aura ONE Limited Edition |
| Clara | Clara HD, Clara 2E, Clara BW, Clara Colour |
| Libra | Libra H2O, Libra 2, Libra Colour |
| Forma and Sage | Forma, Sage |
| Elipsa | Elipsa, Elipsa 2E |
| Tolino | Shine (5th generation), Shine Color, Vision Color |

Physical reading benchmarks are recorded for Clara BW and Clara Colour. Installer recognition alone does not establish a hardware test. [Device benchmarks](device-benchmarks.md)

## PocketBook

Experimental. One 32-bit ARM package passed reading tests on virtual firmware for all nine models below.

| Family | Models |
| --- | --- |
| Verse | Verse Lite (PB619), Verse (PB629), Verse Pro (PB634), Verse Pro Color (PB634K3) |
| Era | Era Lite (PB710), Era (PB700), Era Color (PB700K3) |
| InkPad | InkPad 4 (PB743G), InkPad Color 3 (PB743K3) |

An earlier build was tried on a physical Era Lite. Hardware acceptance of the current build is pending. [Firmware versions and test results](validation/pocketbook.md#virtual-firmware-checks)

## Kindle

Experimental. The development build targets these jailbroken devices. Firmware tests cover individual model and firmware combinations.

| Family | Models |
| --- | --- |
| Basic | Kindle (2019, 2022 and 2024) |
| Paperwhite | Paperwhite 3 (firmware 5.16.2.1.1), Paperwhite 4, Paperwhite 5 and 6 (including Signature Editions) |
| Oasis | Oasis 2 (firmware 5.16.2.1.1), Oasis 3 |
| Scribe | Scribe (2022 and 2024), Scribe 3 and Scribe Colorsoft (finger touch) |
| Colorsoft | First-generation Colorsoft, standard and Signature Edition |

The launcher also recognizes the 2026 Colorsoft model codes. A reading test for that model is still pending.

For tested firmware, emulator results and known limitations, see the [Kindle compatibility record](kindle-compatibility.md).

## Android

Experimental. Kobalt requires Android 9 or later and a 64-bit ARM runtime. These devices have physical test reports.

| Device | Checked on hardware |
| --- | --- |
| BOOX Go 7 | BOOX screen refresh. Reading was also reported on the Go 7 B/W (Gen 2) running Android 13. |
| Google Pixel 9a | Library background and system-bar contrast in the light theme. |

See [Android display validation](validation/display.md#device-results-and-limits) for display checks and remaining issues.
