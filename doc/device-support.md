# Device support

## Kobo and Tolino

Choose the package for your firmware version. See [installation instructions](installation.md#manual-installation).

| Family | Models |
| --- | --- |
| Touch | Touch A/B, Touch C, Touch 2.0 |
| Nia | Nia |
| Glo | Glo, Glo HD |
| Aura | Aura, Aura HD, Aura H2O, Aura Edition 2 (v1 and v2), Aura H2O Edition 2 (v1 and v2), Aura ONE, Aura ONE Limited Edition |
| Clara | Clara HD, Clara 2E, Clara BW, Clara Colour |
| Libra | Libra H2O, Libra 2, Libra Colour |
| Forma and Sage | Forma, Sage |
| Elipsa | Elipsa, Elipsa 2E |
| Tolino | Shine (5th generation), Shine Color, Vision Color |

## PocketBook

The PocketBook package supports the models below on firmware 6.10 or later. It includes two 32-bit ARM readers. The launcher selects the one that matches your firmware. See the [tested firmware versions](validation/pocketbook.md#virtual-firmware-checks) for individual models.

| Family | Models |
| --- | --- |
| Verta | Verta (PB635) |
| Verse | Verse Lite (PB619), Verse (PB629), Verse Pro (PB634), Verse Pro Color (PB634K3) |
| Era | Era Lite (PB710), Era (PB700), Era Color (PB700K3) |
| InkPad | InkPad 4 (PB743G), InkPad Color 3 (PB743K3) |
| Q | Q (PB5084) |

If the package includes [reader updates](building.md#ota-urls), open **Manage updates** in About. Kobalt offers a newer compatible build. Automatic checks use an existing Wi-Fi connection and never install a package. Tap **Not Now** to keep reading or **Update Now** to download and check the package. Kobalt saves your progress and restarts automatically. It reopens the current book if the file is still available. Keep the device awake and disconnected from USB until the book or Library appears. The device does not restart. Keep a backup of your profile before installing another package manually. Older packages can lack the profile version check.

## Kindle

The experimental Kindle package requires a jailbreak. Packages with [reader updates](building.md#ota-urls) offer **Manage updates** in About. Choose **Update Now**. Kobalt reopens your book automatically when the launcher supports it. Follow the [update instructions](kindle-install.md#update-roll-back-or-remove) if the offer asks you to reopen Kobalt yourself. For firmware versions and model-specific caveats, see the [Kindle compatibility guide](kindle-compatibility.md).

| Family | Models |
| --- | --- |
| Basic | Kindle (2019, 2022 and 2024) |
| Paperwhite | Paperwhite 2, Paperwhite 3, Paperwhite 4, Paperwhite 5 and 6 (including Signature Editions) |
| Oasis | Oasis 2, Oasis 3 |
| Scribe | Scribe (2022 and 2024), Scribe 3 and Scribe Colorsoft (finger touch) |
| Colorsoft | First-generation Colorsoft, standard and Signature Edition |

## Android

The Android app requires Android 9 or later. The universal APK supports both 32-bit ARM (`armeabi-v7a`) and 64-bit ARM (`arm64-v8a`).
