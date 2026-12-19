# Kobalt for Kindle: experimental test build

This is an experimental reader for jailbroken Kindles. Keep a backup of your books and Kobalt profile. This ZIP does not install a jailbreak, launcher or firmware update.

## Experimentally supported Kindles

This package supports Kindle Basic (2019, 2022 and 2024), Paperwhite 2 through 6 (including Signature Editions), Oasis 2 and 3, Scribe (2022 and 2024), Scribe 3, Scribe Colorsoft and first-generation Colorsoft (standard and Signature Edition). Scribe support is for finger-touch reading.

For Paperwhite 2, the known compatible firmware is 5.12.2.2. For Paperwhite 3 and Oasis 2, it is 5.16.2.1.1.

Use `Kobalt-kindle-universal.zip` for all supported models. Copy both runtime folders. The launcher selects the matching runtime automatically.

## Before installation

- Complete the jailbreak and its required post-install steps for your exact model and firmware. Follow the jailbreak project's instructions for update protection.
- To launch from the Kindle Library, your jailbreak setup must support [scriptlets](https://kindlemodding.org/kindle-dev/scriptlets.html). You can also use an extension launcher. The tested PW5 setup uses KUALA on firmware 5.19.2.
- Disable the stock device passcode before launching Kobalt. The launcher refuses to start while it is enabled.
- Have enough free USB storage for the extracted package, books and reading data.
- SSH is optional. Normal installation uses USB file transfer.

Use the current [Kindle Modding guide](https://kindlemodding.org/) for jailbreak and launcher setup. KOReader's [Kindle installation guide](https://github.com/koreader/koreader/wiki/Installation-on-Kindle-devices) also explains launcher choices. Kobalt is not installed through KOReader's package-manager commands.

## Install

1. Exit any running Kobalt or KOReader session and wait for Kindle Home.
2. Connect the Kindle for USB file transfer. If USB networking is enabled, switch to USB storage mode using your jailbreak's tools.
3. Extract the ZIP on your computer. Copy the `kobalt` folder and the contents of `extensions` to the top level of the Kindle USB storage. Merge `extensions` with the existing folder. Do not replace or delete other launchers' folders.
4. Confirm that `kobalt/runtime/kindle-armhf/bin/kobalt`, `kobalt/runtime/kindle-softfp/bin/kobalt` and `extensions/kobalt/menu.json` are on the device. They must not be inside an extra ZIP-named folder. Leave `Kobalt-build.json` on your computer.
5. Copy `documents/Kobalt.sh` from the ZIP into your Kindle’s `documents` folder. Put any DRM-free EPUBs you want to read in that folder too.
6. Eject the Kindle safely. Tap **Kobalt** in the Kindle Library. The scriptlet shows the Kobalt logo and **STARTING, PLEASE WAIT** while the reader starts. If your setup uses KUALA, open it and select **Start Kobalt experimental**. The Kobalt Library should appear.

The package includes its own Qt libraries. It does not replace stock firmware libraries or KOReader files.

## Use and exit

Use **Rescan books** in the Library’s three-dot menu after adding EPUBs over USB. The Kindle scans its `documents` folder by default. Open a book from the Library. The Library arrow in the reader closes the book. The Library's three-dot menu contains **Exit Kobalt**. Kobalt shows the same logo with **RETURNING TO KINDLE**. Wait for Kindle Home before copying files or launching another reader.

Kobalt normally keeps Kindle Home in memory while you read. On the 7-inch Colorsoft, Kobalt requires a running stock window manager and a way to repaint Home before it can launch. On other Kindles, low available memory, a missing window manager, or unavailable repaint support can make Kobalt stop Home while you read. Restarting Home on exit can then take a few minutes.

Kobalt uses `.ttf` and `.otf` files from `fonts/` at the top level of the Kindle USB storage. It also checks `kobalt/data/fonts/`. Relaunch Kobalt and open a book to see the fonts under **Sideloaded Fonts** in the Text panel’s font picker.

When you lock the Kindle from Kobalt’s Library, the selected sleep design uses the most recently opened book that has not been marked unread. A private book stays anonymous. Designs that need a reading page use the cached cover when available. A cover-only design with no eligible cover uses the plain Kobalt sleep screen.

For a first test, check taps, page turns, a full refresh after closing a menu, brightness, warmth, battery, sleep and wake. Open and close a book several times, then exit to Kindle Home. Report the model, firmware, source revision from `Kobalt-build.json`, exact action and result. Remove private information before sharing logs from `kobalt/logs`.

For [custom StarDict dictionaries](reader/dictionaries.md#custom-stardict-dictionaries), create `kobalt/data/dictionaries/` and extract each archive there. Open a book and select the dictionary in the lookup panel. The first opening can take longer while Kobalt indexes the files.

Kobalt can also look up headwords in DRM-free Mobipocket dictionaries installed under `documents/dictionaries`. It indexes them under `kobalt/data/kindle-dictionaries` before the reader starts. The first launch after adding a dictionary takes longer. Kobalt uses Kindle’s default dictionary for the book language when it can read that dictionary. You can also select a dictionary for an individual book. The Mobipocket importer does not support inflected forms, KFX dictionaries or dictionaries over 64 MiB compressed or unpacked.

## Update, roll back or remove

Exit Kobalt and wait for Kindle Home first. Back up the entire `kobalt` folder, especially `kobalt/data`, before an update. Copy the new package over the old runtime and preserve `kobalt/data`. If you launch from the Kindle Library, also update `documents/Kobalt.sh`. The ZIP contains no profile and should not replace it. Keep the ZIP and build manifest together so you can identify the installed version.

To roll back, restore the previous runtime and its matching profile backup together. A newer profile is not guaranteed to work with an older build.

To remove Kobalt, back up your profile, then delete `kobalt`, `extensions/kobalt` and `documents/Kobalt.sh` through USB storage. Leave all other extension folders and your books alone.

## If the screen stops responding

If Kindle Home responds but Kobalt will not reopen, check `kobalt/logs/launcher.log` over USB. A failed repaint or request to open Home does not keep Kobalt locked after the launcher finishes. If the log says `Launch lock retained`, the launcher could not resume a paused service or clean up a mount. In that case, restart the Kindle before trying again.

Allow a few minutes for normal exit recovery. If it does not recover, hold the power button until the Kindle restarts using its normal forced-restart procedure. The launcher does not install Kobalt as a boot service. After reboot, use USB storage to remove or replace the package before retrying. Do not repeatedly launch Kobalt while an earlier session is still exiting.

Experimental builds can still freeze or fail to restore the stock interface. Emulator tests do not establish physical panel behavior, standby power use or USB recovery. Only install on a device whose normal restart and jailbreak recovery procedures you understand.
