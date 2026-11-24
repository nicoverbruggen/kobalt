# Kobo updates

Kobalt installs two binaries. Nickel loads `libkobalt.so` from its internal imageformats directory. This bootstrap loads the reader and updater from `.adds/kobalt/releases/current/package/libraries/kobalt.so`. The package’s fonts and other resources live in the adjacent `assets/` directory. The active profile lives in `.adds/kobalt/userdata/`.

## Download and install

On builds configured with the update API, open Settings → About → Manage updates... and choose an update channel. Tap Check for updates now to search now. Automatic checks are off by default. When enabled, Kobalt checks once per day when a book opens with Wi-Fi connected. When a new version is available, choose **Update Now** to install it or **Not Now** to keep reading. Beta is the default and checks official GitHub releases, including prereleases. Stable appears from v1.0 and checks official stable releases. Nightly checks the selected Qt5 or Qt6 upload at the channel endpoint. When the endpoint selects GitHub, Nightly follows Beta. Each channel checks its configured source first. When the source is None, the reader shows “You have the latest version” and skips the release lookup. All channels require a newer version. Numbered nightly tags such as `v1.1-nightly.3` sort before the first alpha of the same base version. The user confirms the version and restart. A progress window shows a progress bar during download and unpacking, then reports backup, installation and restart. The updater downloads over HTTPS and checks the asset size and the GitHub SHA-256 digest when available. It checks the unsigned manifest inside the ZIP against the release tag and firmware family, then verifies the size and SHA-256 of every file it stages. Trust in the download comes from the HTTPS release source.

After closing the reader and flushing profile writes, the updater snapshots the profile, moves the old release to `releases/rollback/`, publishes the staged release at `releases/current/`, and requests a device restart. OTA only replaces the SD package. A website install can also replace the internal bootstrap.

## First boot and recovery

The bootstrap records a trial before loading the new binary. The trial stays open until the reader opens a book with its database ready and records acceptance. If the candidate cannot load, the bootstrap restores the previous package and its matching profile snapshot. If the device restarts during an unaccepted trial, recovery runs before loading the reader. The matching snapshot lets the old reader open its database after a one-way migration. There is no manual revert after acceptance because the snapshot can then contain stale reading data.

Deleting `.adds/kobalt/releases/uninstall` disables Kobalt at restart and leaves the SD files in place. Ordinary startup parks the bootstrap outside Nickel’s plugin directory until the reader’s NickelHook safeguard has cleared. During an OTA trial, the bootstrap stays available so a crash can be recovered on the next boot.

A future website upgrade can adopt the same snapshot and release rotation.
