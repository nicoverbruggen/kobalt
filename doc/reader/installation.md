# Install Kobalt on Kobo

Choose the ZIP for your Kobo’s firmware version.

| Firmware | Download |
| --- | --- |
| 4.38.21908 or later 4.x | `Kobalt-qt5.zip` |
| 5.18 or later 5.x, or 6.x | `Kobalt-qt6.zip` |

1. Connect your Kobo to your computer and extract the ZIP. Enable hidden files so you can see `.adds` and `.kobo`.
2. Copy `.adds` to the root of the Kobo drive. Merge it with the existing folder.
3. Copy `.kobo` to the drive root and merge it too. Eject the Kobo and disconnect USB. The device installs Kobalt and restarts.

If you see **Kobalt can't start**, you can still use the built-in reader. For a possible mod conflict, disable the other mods and restart the device. If Kobalt starts, enable one mod at a time and restart after each change. If Kobalt still cannot start, check the firmware and package in the table above. For a storage error, check the free space on the Kobo.

## Update

You can update through the Kobalt website. Follow its installation steps with your Kobo connected over USB.

To update directly on a Kobo with OTA support, open **Settings → About → Manage updates... → Check for updates now** in Kobalt. To check once a day when you open a book on Wi-Fi, choose **Daily** under **Automatically check for updates**. Installing an update saves your progress and restarts the Kobo. If you started the update from a sideloaded EPUB, leave the Kobo untouched so Kobalt can [reopen your book](kobo-ota.md#first-boot-and-recovery) after it checks the installation.

## Uninstall

Delete `.adds/kobalt/releases/uninstall` from the Kobo drive. Older builds use `.adds/kobalt/uninstall`. Eject the Kobo and restart it if it does not restart automatically. Nickel resumes opening books. Your Kobalt settings and reading data stay on the drive. Nickel keeps skipping the `.adds/kobalt` folder, so Kobalt's covers and images do not show up as books. To read books from `.adds/kobalt/books` in Nickel, move them to another folder on the drive.
