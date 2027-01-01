# Installation instructions

> [!IMPORTANT]
> Back up your books and reading data before installing, updating or removing Kobalt.

Open [Kobalt releases](https://github.com/nicoverbruggen/kobalt/releases) and choose a release. Under **Assets**, download the package for your device. Check the [supported models](device-support.md) first.

- [Kobo](#manual-installation)
- [Android](#install-on-android)
- [PocketBook](#install-on-pocketbook)
- [Kindle](kindle-install.md)

### Install on Kobo

#### Automatic installation via Chrome

The easiest way is via [the website](https://kobalt.nicoverbruggen.be). Click on **Install or remove on Kobo** and you should follow the steps on the website. The website will check if your device is compatible.

#### Manual installation

Check the firmware version on your Kobo and choose the matching package.

| Package | Firmware
|---|---|
| `Kobalt-qt5.zip` | 4.38.21908 and later 4.x (tested up to 4.46)
| `Kobalt-qt6.zip` | 5.18 and later 5.x, and 6.x (tested up to 6.0.2)

_(*) Due to how software updates work on Kobo OS 6, you may need a future version of [NickelModManager](https://github.com/nicoverbruggen/NickelModManager) to avoid needing to reinstall mods._

1. If you just updated Kobalt on your Kobo, wait for **Checking Kobalt installation** to finish successfully before connecting over USB. Kobalt confirms the update automatically after it draws the first page of a built-in sample book. If the check fails, follow the [recovery instructions](reader/kobo-ota.md#first-boot-and-recovery). Older versions without this check require you to open a book in Kobalt first.
2. Connect your Kobo over USB and extract the ZIP package on your computer. Show hidden files so you can see `.adds` and `.kobo`.
3. Copy the complete `.adds` folder to the root of the Kobo drive. Merge it with the existing folder and replace matching package files. Keep other apps, settings and reading data.
4. Copy the complete `.kobo` folder from the extracted package to the same drive root. Merge it with the existing folder. Firmware 4 uses `.kobo/KoboRoot.tgz`; firmware 5 and 6 use `.kobo/Kobo.tgz`.
5. Eject the Kobo safely, disconnect USB and let it install the update.

Copy every file supplied in the ZIP, keeping its folder path. Copy `.adds` before `.kobo` so the assets are present when the update starts. Do not copy only the `.tgz` file or unpack it yourself. Kobalt creates its support files and installation marker on first startup.

### Removing Kobalt from Kobo devices

#### Automatic removal via Chrome

Like the installation, the easiest way is via [the website](https://kobalt.nicoverbruggen.be). Click on **Install or remove on Kobo** and you should follow the steps on the website. Removal is the easiest this way.

#### Manual removal

1. Connect your Kobo over USB. Delete only `.adds/kobalt/releases/uninstall`. Older builds use `.adds/kobalt/uninstall`.
2. Eject the Kobo safely and disconnect it. Restart it if it does not restart automatically. Your books and reading data stay on the drive. Nickel keeps skipping the `.adds/kobalt` folder. To read books from `.adds/kobalt/books` in Nickel, move them to another folder on the drive.
3. If you also want to remove Kobalt's data, reconnect over USB. Back up anything you want to keep, including books in `.adds/kobalt/books/`. Delete `.adds/kobalt/` and eject the Kobo safely.

### Install on Android

1. On a device running Android 9 or later, download `Kobalt-android-universal.apk`. The same APK works on 32-bit and 64-bit ARM devices.
2. Open the APK from your downloads. If Android asks for permission, allow the browser or file manager you used to install apps from this source, then return to the installer.
3. Tap **Install** or **Update**, then **Open**. If you granted permission just for this installation, you can turn it off again.

To update manually, open the newer APK over the existing installation. If Android refuses the update, check that you have a newer official release. Uninstalling first can erase your reading data.

#### Remove from Android

Open **Settings → Apps → Kobalt** and choose **Uninstall**. Android removes Kobalt's private app data. Keep a separate copy of any books and reading data you want to retain.

### Install on PocketBook

1. Download `Kobalt-pocketbook-universal.zip` and extract it on your computer. The package includes both ARM readers.
2. Close Kobalt if it is running. Connect the PocketBook over USB and select **PC Link**. Show hidden files and folders so you can see `system`.
3. Copy the contents of the extracted `applications` and `system` folders into the matching folders at the top level of the PocketBook's internal storage. Merge folders and replace matching package files. Keep other applications, `applications/kobalt/profile/` and `applications/kobalt/installation/` intact.
4. Check that `applications/kobalt.app`, `applications/kobalt/` and `system/bin/kobalt.app` are on the drive, outside any folder named after the ZIP.
5. Eject the PocketBook safely, disconnect USB and open **Applications → Kobalt**. On a fresh installation, **System Integration** may appear once. Choose whether to open EPUB books in Kobalt by default and whether to show Kobalt's Library. Tap **Finish** to return to the launcher, **Continue** to open the Library or **Cancel** to leave both choices unchanged.

To update manually, repeat the copy steps with the newer ZIP. To change the reader later, choose **Applications → Kobalt → System Integration** or **More → System Integration** in Kobalt's Library.

#### Remove from PocketBook

1. If Kobalt is the default EPUB reader, turn off **Open EPUB books in Kobalt by default** in **System Integration**. Confirm **Restore defaults** and check that an EPUB opens in the previous reader. Kobalt may still appear in **Open with**.
2. Close Kobalt and reconnect in **PC Link** mode. Back up `applications/kobalt/` to your computer. This folder contains your profile.
3. Remove only `applications/kobalt.app`, `system/bin/kobalt.app`, `applications/icons/kobalt-pbec-106x110.bmp` and `applications/icons/kobalt-pbec-106x110_f.bmp`. Once you have verified your backup, remove `applications/kobalt/` and eject safely.

### Install on Kindle

Download `Kobalt-kindle-universal.zip`. Follow the [Kindle prerequisites and installation steps](kindle-install.md#before-installation) for your jailbroken device. The same guide covers [updates, rollback and removal](kindle-install.md#update-roll-back-or-remove).
