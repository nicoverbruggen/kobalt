# Installation instructions

### Install on Kobo

> [!IMPORTANT]
> Keep a backup of your books and reading data before testing, no matter whether you use the website or not. I have done my best to make Kobalt as stable and safe as possible, but you should always have a backup, just to be safe.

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
