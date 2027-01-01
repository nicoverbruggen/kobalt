# Kobalt user guide

This guide explains how Kobalt works, what it does with your reading data, how it treats Wi-Fi and battery, and what it cannot do. For the technical details, see [Sync data](sync-data.md) and [Power mechanisms](power-mechanisms.md).

## How Kobalt works on a Kobo

- On a Kobo, Kobalt runs inside Kobo's own software, Nickel. Kobalt opens supported books from My Books, including EPUB, FB2 and TXT. Use Kobalt Library for FB2.ZIP, Markdown and books missing from My Books. Nickel still manages Home, the store, sync, Wi-Fi, sleep and dictionaries.

- You can make Kobalt your default reader, or open a book with it from the book's long-press menu. When you close the book, you return to Kobo's own screens.

- To show the Kobalt tab, turn on **Settings > System > Show Kobalt Library**. Tap **Open Library** to browse your books. You can still choose the default reader for My Books independently. To show only a private collection, put at least one readable book in `.adds/kobalt/books`. Remove the last readable book from this folder to see the normal shelf again.

- On supported Kobo Clara Colour and Libra Colour readers, select **Use grayscale across your Kobo** under **More > Settings > Manage Kobalt** or **Settings > System** in a book. Both menus list it under **System Integration**. The first time you turn it on, Kobalt asks you to confirm. Close the reader's Settings to apply changes you make in a book. Home, My Books, covers and menus also appear in black and white. You can turn the switch off in either menu to restore color. The physical color filter and its grain remain visible.

- To find a setting, open **Settings** and tap the magnifying glass. Type a word from the name or description, such as `spacing`. Tap a result to go to its page. A line marks the setting so you can find it before you make a change.

- In Kobalt Library, choose **More > Settings** to change reader preferences. Open a book to change settings for that book.

- Kobalt keeps its reader settings, bookmarks, highlights and notes in `.adds/kobalt/userdata/` on your Kobo. For books in My Books, it also tells Kobo's software where you are, so the Home screen, your library and Kobo's sync show the right progress.

## What Kobalt cannot do

- **Protected books.** Books with any kind of DRM open in Kobo's own reader instead. This includes protected Kobo store books and library loans. Kobalt contains nothing that can remove or work around DRM.
- **Other formats.** PDFs, comics and previews also open in Kobo's own reader. You see "Opening in built-in reader" when this happens.
- **Highlights and notes in Kobo's cloud.** Kobalt keeps your bookmarks, highlights and notes on the device. They are not sent to Kobo or to a sync server, and they do not appear in Kobo's own reader.
- **Firmware.** Kobalt needs a supported Kobo software version: 4.38 or later 4.x with the Qt 5 package, or 5.18 or later with the Qt 6 package. Check your version before you install.

## Send books over Wi-Fi

1. Connect your Kobo or PocketBook and your phone or computer to the same trusted Wi-Fi network. No internet connection is needed. The connection is local and unencrypted. Some guest networks prevent devices from reaching each other.
2. Choose **More > Transfer Books** in Kobalt Library. With the Library off, choose **Transfer Books** in Manage Kobalt on Kobo or in the Kobalt menu on PocketBook. If needed, PocketBook prompts you to connect.
3. Scan the QR code to pair automatically. Or type the numeric address or **http://kobalt.local** shortcut shown on the reader, including any port number, and enter the four-digit PIN. If the shortcut fails, use the numeric address.
4. On **Send books**, select **Send books to Kobalt** or drop books onto the page. Keep the page open until the transfers finish, then tap **End Wi-Fi Transfer** on your reader.

You can send several DRM-free books at once. Supported formats include EPUB, KEPUB, FB2, FB2.ZIP, UTF-8 plain text and Markdown. Each upload can be up to 200 MB. Markdown and TXT must also fit in the reader’s available memory. Large FictionBooks need free storage for chapters and images. Anyone with the QR link or pairing code on your network can send books while the screen is active. Paired browsers can also download existing books while the session is active. Choose **Download books** to browse the Books directory or the current transfer folder. Use **Download folder (.zip)** for a complete folder or **Select folders** to save several folders in one ZIP. See [Transfer Books](reader/library.md#transfer-books) for file locations and interruptions.

## Syncing your progress

Kobalt can sync in two ways:

- **Kobo's own sync** works for books that came through your Kobo account: books from the Kobo store, or from a server that replaces Kobo's, such as BookOrbit or Grimmory. You do not set anything up in Kobalt for this.
- **KOSync** is for your own books. You sign in to a KOSync server in Kobalt's settings. It works on Kobo, Android and the desktop app.

- A book uses one of the two, never both.

### Kobo's own sync

- For a book from your Kobo account, Kobalt saves the same reading information as Kobo's own reader.
  - Where you are in the book.
  - How far you are, in percent, in the book and in the current chapter.
  - How much time you have spent reading, and the estimated time left.
  - Whether you are reading the book or have finished it.
  - Your reading sessions, including when you started and stopped, how far you got and how many pages you turned.

- Kobalt saves this on the device when you close the book, when the device goes to sleep, when you connect it to a computer and when you turn it off.
  - It does not save on every page turn, so turning pages stays fast. Your Kobo sends the information to the server the next time it syncs.
  - To sync now, go to the Home screen, tap the sync icon at the top and choose **Sync now**.

- If you read the same book on another device and it is further along, Kobalt asks whether you want to go to that position. It never moves without asking.

- Servers that replace Kobo's use the information in their own way.
  - BookOrbit shows your reading sessions, with their length and how far you got. Grimmory uses your position and percentage and does not show sessions.
  - If a server shows your progress but no reading sessions, the server may ask your Kobo for privacy consent that your account does not give. That is a setting on the server.

### KOSync

- KOSync is a free sync system that KOReader and other readers also use. Kobalt can use it for any book that does not come from your Kobo account.

- Open **Settings → Sync** and sign in with your server address, username and password. Create the account on your server first.
- Review your choices. Kobalt always syncs your reading position. CrossPoint Sync also supports highlights, notes and bookmarks. You can turn off annotation sync or sending the file name, title and authors before you confirm. Underlines sync as highlights. Pin icons and your choice of underline stay on this device. Kobalt warns you when a passage, note or bookmark name is too long to sync. You can still save it here. If you edit a note or bookmark name on two devices, Kobalt keeps both versions. Open **Settings → Sync → Review changes** to choose which one to keep.
- Tap **Start syncing** to sync now, or **Finish later** to stay signed in with sync paused. In a manual mode, **Finish setup** saves your choices and waits for you to tap **Sync now**.
- To change your choices later, open **Device and sync options**. To change servers or sign out, open **Account**.

Open **Settings → Sync → Sync mode** to choose how to sync.

- **Automatic sync** follows your schedule. To sync between scheduled checks, tap **Sync now** or turn on **Settings → Sync → Automatic sync settings → Always show Sync button** for a toolbar shortcut.
- **Fully manual** syncs when you tap the toolbar button or **Sync now**. Kobalt asks before moving you.
- **Manual with smart sync** uses the same buttons. Like CrossPoint, Kobalt keeps the furthest position. It asks you to choose if it can't tell which position is further along.

For example, you sync chapter 3 in Kobalt, then read to chapter 5 on another device and sync there. Tap **Sync now** in Kobalt and smart sync takes you to chapter 5. Read on to chapter 6 and tap again to send chapter 6 to the server.

If you go back to reread chapter 3 and want to sync that earlier position, choose **Fully manual**. Smart sync would take you back to chapter 6.

Select **Automatic sync**, then tap **Automatic sync settings** to change the schedule and choose whether Kobalt jumps ahead.

- **While you read** sets how often Kobalt sends your progress as you read.
  - Choose every page, every minute, every 5, 15 or 30 minutes, every hour, or never. The default is every 15 minutes. Kobalt checks when you turn a page, so a book you leave open does not sync until you read on.
  - If those syncs are on, it also syncs when the device sleeps or you close the book. Syncing more often uses more battery.
- **When you open a book** gets your latest progress.
- **When your device sleeps or wakes** is available only on Kobo. Kobalt sends your progress before sleep if you are online, and gets your latest progress when you wake the device.
- **When you close the book** sends your progress if you are online.
- **Jump ahead automatically** applies later progress from another device during automatic sync. It is off by default. Moving back still asks first, and **Sync now** still asks before moving.

On a Kobo you also choose what happens while you read and Wi-Fi is off:

- **Wait** keeps your progress on the device until Wi-Fi is on again. This uses the least battery.
- **Turn on Wi-Fi** lets Kobalt turn Wi-Fi on, sync, and turn it off again.

- The sync when you open a book and the sync after you wake the device can also turn Wi-Fi on. See [Battery and Wi-Fi](#battery-and-wi-fi) for when Kobalt turns it off again.

- If Kobalt cannot connect three times in a row, it stops trying until you wake the device or tap **Sync now**.

- A progress update sends the book identifier, your position and percentage, and your device's name and identifier. **Send document metadata** adds the file name, title and authors. If you enable **Sync highlights, notes and bookmarks**, CrossPoint Sync also receives those items and their deletions. Kobalt does not send reading time.

## Battery and Wi-Fi

- Wi-Fi uses a lot of battery on an e-reader. Kobo's software turns it on for syncs and downloads, and a few seconds after every wake, and turns it off again after a while.

### Page numbers after a layout change

Open **Settings → System → Power Savings → Hybrid engine pagination** to choose when Kobalt recalculates page numbers after you change the text settings or layout. You can keep reading while Kobalt shows estimated page numbers.

- **Default** waits 15 seconds or until you turn a page, whichever comes first. Opening **Navigate** also ends the wait.
- **Battery Efficient** waits until at least 60 seconds have passed and you have turned at least three pages.
- **Quick** starts right away.

If you try another layout, the wait starts again. This lets you compare fonts without recalculating the whole book after each change.

### When Wi-Fi goes off

Kobo's software turns Wi-Fi off:

- about 20 seconds after the device goes to sleep if Wi-Fi is already on and Kobo permits shutdown
- about 2 minutes after the last network activity, on Kobo software 5 and 6
- on Kobo software 4, only when 15 minutes have also passed since Kobo's software last started or last opened a book in its own reader. Because of this, Wi-Fi can stay on for about 15 minutes after a sync.

On supported versions of Kobo software 4, Kobalt asks Kobo to check again after two minutes without network activity if Bluetooth is off. This works while you read. Kobalt waits for a pause in touch input and leaves the decision to Kobo. Turning Wi-Fi off can briefly delay a tap.

If Wi-Fi turns on after the device goes to sleep on Kobo software 4, Kobalt waits 20 seconds before asking Kobo to check whether it can turn Wi-Fi off. Kobalt leaves active syncs alone and cancels the check when the device wakes.

### When Kobalt turns Wi-Fi off

- If Kobalt turned Wi-Fi on to sync with KOSync, it turns Wi-Fi off when that sync ends. This is also true when the sync fails, or when you tap **Cancel sync**, close the book or put the device to sleep during the sync.
- If Wi-Fi was already on, a KOSync sync leaves it on. Kobo's idle timeout still applies.
- **Sign in**, **Sync now** and the sync button in the toolbar leave Wi-Fi as it is.

### Smart Wi-Fi power saving

On supported Kobo devices with firmware 4, **Smart Wi-Fi power saving** is on by default. You can turn it off under **Settings → System → Power Savings**.

- To save battery, Kobalt can turn Wi-Fi off after the first page appears. It waits for one second without input so you can turn a page or open the menu immediately.
  - With **Smart Wi-Fi power saving** on, Kobalt also turns Wi-Fi off at once when the device goes to sleep, after the sleep sync if KOSync syncs at sleep. Without it, Kobo's software does this about 20 seconds later.
  - If you turn Wi-Fi on in **Connections**, the power saver leaves it alone until you turn it off or close the book. Kobo's own timeouts still apply.

- Kobalt turns Wi-Fi off only when nothing needs it.
  - Bluetooth is off. Kobalt leaves Wi-Fi alone while Bluetooth is on, or when it cannot tell.
  - The book is outside your Kobo account. Kobo's sync needs Wi-Fi to send your progress for books in your account.
  - When a book opens, automatic KOSync is off or you have yet to set up KOSync. At sleep, the sleep sync has already ended, so automatic KOSync does not keep Wi-Fi on.
  - Kobo's software is not syncing at that moment.
  - If you enabled automatic update checks and today's check is due, Kobalt keeps an existing connection for the check after the first page appears.

- Kobo's software takes a moment to turn Wi-Fi off. A tap during that step can take longer to respond.

- When you wake the device, Kobalt skips Kobo's automatic Wi-Fi reconnect if it recognizes the request and the same rules as at book opening apply. Scheduled sync, **Sync now**, the store and the browser can still connect. While Kobalt Library or a local document is open, Kobalt can defer scheduled sync.

### Bluetooth

- Kobalt never turns Bluetooth on or off. When you turn pages with a Bluetooth remote, Kobalt tells Kobo's software that the remote is in use, so Kobo's software keeps Bluetooth on. On Kobo software 4 this also keeps Wi-Fi on longer while you use the remote.

### Background activity

- While you read, Kobalt reacts to signals from Kobo's software, for example when a sync finishes or the device wakes, instead of checking again and again.
  - About once a minute it updates the clock, and it refreshes its estimate of your reading speed while the page or the menu shows the time left.
  - It checks for a newer position from another device only after Kobo's software reports a sync. KOSync while reading follows the schedule you choose. While the device is asleep, none of this runs.
