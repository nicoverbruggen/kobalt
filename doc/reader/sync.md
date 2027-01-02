# Progress sync

System > Hidden features > KOSync hides the Sync page and toolbar button and stops all KOSync requests.

- Applying it cancels an active request and discards a pending remote-position choice. Account credentials remain saved. Uncheck it to make KOSync available again. On Kobo and Tolino, the device’s own sync stays active.

## KOSync accounts

- Open Settings → Sync to sign in with an existing KOSync account. You can also sign in and set the schedule from Library → More → Settings → Sync. Open a book to use Sync now.
  - Enter your server URL, username and password. Until a server is set, the field starts with `https://`.
  - Saving only that prefix leaves the server unset. The server can use HTTP or HTTPS. HTTPS is the default. HTTP sends authentication and progress without encryption; use it only on a trusted network.
  - Include a path prefix if the server is hosted under one. Do not include credentials, a query or a fragment in the URL. Kobalt does not register new accounts. Device name defaults to the detected model followed by “(Kobalt)”.
  - If a reverse proxy requires credentials, open **Advanced** after entering the server URL. Choose **Add header** to enter a name, then tap its value to fill it in. Repeat for each header. **Cloudflare Access** adds any missing `CF-Access-Client-Id` and `CF-Access-Client-Secret` names without changing existing values. Clear a name to remove the header. Use HTTPS. Kobalt sends them to that server during detection, sign-in and sync. It masks the values and never follows redirects. Change them in Account and sign in again. Changing the URL clears the draft headers.
  - **Server type** defaults to **Auto-detect**. In Account, Kobalt shows CrossPoint Sync or KOSync compatible next to Auto-detect. Other detected names appear below the server address. It recognizes the official KOReader endpoint, Calibre-Web Automated, Calibre-Web NextGen, Grimmory, BookOrbit and CrossPoint Sync. After successful sign-in, an unidentified server is shown as KOSync compatible. For a saved account, Kobalt checks for a missing product label after a successful progress sync or when you open Sync settings while connected. It keeps the saved URL and credentials.
  - Choose **CrossPoint Sync** to use a CrossPoint server that Kobalt could not identify. Choose **Standard KOSync** to sync progress only. Both choices use the exact URL you enter. You can change this setting while signed in with a standard account. A signed-in Calibre-Web account uses its own authentication and hides the picker.
  - A recognized server can use its website URL or its full sync endpoint. If a reverse proxy hides the product page, use the full sync endpoint for a standard KOSync server. Calibre-Web sign-in requires a recognized setup page and HTTPS. Use a Calibre-Web app password if the server offers one.
  - Review what to sync. Tap Change to use another account. Reading progress is always included. On CrossPoint Sync, metadata and annotation sync are selected initially. You can turn either off. Other servers show a disabled annotation option.
  - Start syncing confirms automatic sync and requests the first sync. If you select a manual mode, Finish setup saves your choices without a request. Finish later keeps the account signed in with sync paused, even after a restart. Accounts set up in an earlier version keep their existing choices.
  - Open Account to change the server or username or to sign out. Open Device and sync options to change document matching, metadata, annotations and the device name. Edit the device name or clear the field to restore the default. Mac uses its hardware model identifier; unrecognized Kobo models use “Kobo (Kobalt)”. The device ID stays the same when the name changes.
  - The Sync page shows the last successful progress sync for this account on this device in local time. It shows Today or Yesterday for recent syncs and the date for older ones. This timestamp survives restarts. On a direct USB connection, the timestamp shares the book's save deadline. A queued write can be dropped if the deadline expires. Failed or cancelled attempts do not change it.

- Sign in checks the server URL, username and password before connecting. It identifies the first field that needs attention. After a failed attempt or a cancelled Wi-Fi prompt, you can edit the fields and tap Sign in again. Kobalt keeps the password in memory for this retry. Successful sign-in, sign-out, sleep and leaving Sync clear the password field.

- Without a successfully authenticated account, KOSync does not start periodic checks, prepare a network connection, delay opening or show a sync prompt.
  - Confirm Sign out to disconnect the account on this device. Local reading progress stays available. Signing out or choosing either manual mode stops periodic syncs. When signed in, eligible books show a Sync button beside Search in both manual modes.
  - In Automatic sync, turn on **Settings > Sync > Automatic sync settings > Always show Sync button** to use **Sync now** from the toolbar without changing your schedule. This option is off by default. Zen keeps **Sync now** in Settings.
  - Starting a sync from the toolbar closes the reading menu so Kobalt can show a position choice or make a smart jump without another tap.
  - In either manual mode, the first tap explains manual sync and offers Sync now or Cancel. Confirming remembers the explanation; later taps sync immediately. Cancel leaves the menu open and keeps the explanation for the next tap. Neither manual mode syncs on open, close, sleep, wake or Android pause.
  - Signing in prepares a connection only after the user requests it.

- Account editors keep focus on the text field when tapping the keyboard. Key presses do not move focus to the modal backdrop or refresh the whole screen.

- The password editor starts with masked text. Tap Show to reveal the password and Hide to mask it again. Both actions keep the cursor, selection and keyboard in place. Closing the editor or moving the app to the background masks the password. Reopening the editor always starts masked. The visibility choice is not saved.

- Downloaded Kobo titles, including Kobo Cloud EPUBs, use Kobo's own progress sync.
  - When you open a book or wake the reader, Kobalt asks Nickel for that book's reading position. If the server has a newer position, you can keep reading here or go to the synced position.
  - The Sync tab names the service that syncs the open book, says that KOSync is disabled for it, and explains that Kobalt keeps annotations, bookmarks and saved words on this device.
  - Account fields, sync controls and KOSync status are hidden for these books. Sideloaded EPUB and KEPUB files remain eligible for KOSync, including when opened from Kobo's library. Their local Nickel progress continues to be saved. Desktop and Android books use KOSync.

## Automatic and manual sync

On CrossPoint Sync, you can return to an earlier chapter and sync that position. When Kobalt decides to replace an existing position, it uses CrossPoint’s progress API even if annotation sync is off. Choosing Standard KOSync on a CrossPoint server can leave the later position in place despite a successful response.

The Sync mode row under Configuration shows the current mode. It opens a sheet with three choices.

- Automatic sync is selected during setup. It uses the schedule below.
- Fully manual syncs only when you tap the toolbar button or Sync now. Kobalt asks before moving to a different position.
- Manual with smart sync uses the same buttons. It follows [CrossPoint's Smart sync rule](https://github.com/crosspoint-reader/crosspoint-reader/blob/develop/USER_GUIDE.md). Kobalt jumps to a later server position or uploads a later local position in the same sync. It uploads if the server has no position. Matching positions need no change. If the engine cannot compare the positions, Kobalt asks you to choose.

The Automatic sync settings row appears only when Automatic sync is selected. Tap the caption or any part of the preview to open the schedule. Closing it returns to Sync. Zen also offers this sheet from the mode picker. Both manual modes keep the saved schedule.

- While you read comes first.
  - It syncs a changed position at the chosen interval: every page (at most every 30 seconds), every minute, every 5, 15 or 30 minutes, every hour, or never. The default is every 15 minutes.
  - There is no timer: when the reader shows a new position, it syncs if the interval has passed since the last sync. A book left open does not sync until the next page or, if those syncs are on, sleep or close.
- When you open a book, When your device sleeps or wakes, and When you close the book each have a checkbox, on by default. Tapping anywhere on the row toggles it. The sheet shows only the moments the platform has.
- Kobo, Kindle and PocketBook offer sleep and wake and the Wi-Fi choice. Desktop and Android leave both out: desktop has no device sleep, and Android syncs when the app pauses instead.
- With automatic sync on, Android first saves progress locally, then schedules a short KOSync attempt through WorkManager.
  - The reader starts one annotation exchange per pause. It can run while WorkManager syncs progress. If Android suspends the exchange or the network fails, Kobalt retries once when the app returns to the foreground. If Android stops the process, pending annotations retry on the next book sync.
  - Failed connections retry when a network is available, including after process death or a device restart. A boot receiver initializes WorkManager without opening the reader. Android may delay the attempt because of battery restrictions.
  - Returning to the app cancels these pending attempts; the reader handles sync again. A queued attempt fetches server progress before uploading and stops if that progress differs from its saved comparison. It cannot ask which position to keep in the background.
- The desktop e-reader previews show the Kobo moments, and the phone previews show the Android ones.
- The interval list opens over the sheet and pages on short screens. A periodic sync only contacts the server when the position differs from the last successfully synchronized position.
- The Wi-Fi choice controls what periodic sync does when Wi-Fi is off.
  - Wait keeps the position local until a later sync finds a connection.
  - Turn on Wi-Fi connects silently for the periodic sync and turns Wi-Fi off again when that sync ends. Kobalt turns Wi-Fi off only when it turned it on for this sync.
    - A connection that was already up, or that the user started, stays on. On Kobo, turning Wi-Fi off waits briefly on the main thread; see [the main-thread guard](../validation.md#main-thread-guard).
- After three background connections in a row find no network or get no answer within the ten-second sync deadline, periodic syncs stop trying until the device wakes, the user taps Sync now or a sync finds Wi-Fi connected.
  - This count lives in memory only. Opening and waking connect silently as before, whatever the Wi-Fi choice. With Never, the Wi-Fi choice is gray.
- The time of a successful sync is saved in the background; a failed save is logged and shows no message. Failed attempts remain eligible for retry.
- Opening keeps the loading screen for up to 0.5 seconds while sync runs. If sync is still pending, Kobalt presents the reader with a cancellable Syncing popover while the same request continues. Cancel sync cancels that attempt.
- On the Sync page, Sync now updates the status at the top and changes to Cancel sync. A position choice or a server fallback still opens a dialog. Outside this page, Sync now shows the progress popover after connection preparation finishes.
- After a successful sync, any visible Syncing popover changes to Sync complete and confirms that reading progress is up to date.
  - It has no button and closes automatically after 1.5 seconds. On Kobo, this visible confirmation briefly prevents CPU standby so its dismissal timer can finish. Sleeping or closing the reader dismisses it immediately.
  - Background checks and fast opening checks that show no popover stay quiet.
- A required position choice replaces the progress popover without showing success first. If the reader is still busy when a server response arrives, sync waits for the reader within the same deadline and then continues without fetching the response again. If a second page turn is queued, Kobalt compares the synced position with the page you reach after both turns. An unsuccessful opening check returns to the saved local position after at most ten seconds.
- On PocketBook, a failed silent connection on wake retries after 0.5, 1.5 and 3 seconds within the original ten seconds. If setup still fails, Kobalt checks for an existing connection after successive waits of 5, 10 and 20 seconds. These checks do not turn on Wi-Fi or keep the CPU awake. The waits count standby time. An overdue check runs when the event loop resumes, with no burst of missed checks. When the connection returns, Kobalt checks the server position and syncs enabled annotations without waiting for a page turn.
- PocketBook silent connections need a saved network and an enabled firmware network manager. A worker calls `NetConnectSilent` inside the initialized InkView process. Kobalt respects flight mode and a disabled manager. Silent requests share one call. If the sync deadline expires, the reader stops waiting. The firmware call can still finish later. A manual request waits up to ten seconds for the call to return. It reuses a successful connection or opens the picker if the call fails. The time limit ends when the picker opens.
- Opening, wake and manual reads retry transient connection failures after 0.5, 1.5 and 3 seconds, within that same ten-second budget, so a connection can recover after wake.
  - Cancellation stops scheduled retries. Periodic reading checks and final close/sleep reads keep one attempt. Uploads, HTTP failures and TLS failures are not retried automatically. Sign-in reads use the same bounded retry behavior.
- KOSync fetches the server position before sending a changed local position. A failed request leaves the local position saved and retries on a later check.
- Closing or sleeping saves the local position first. A final sync normally has two seconds.
  - On PocketBook, toolbar Back and physical Home use **When you close the book** and keep the book open. Back waits for the final sync before showing Home. Physical Home shows Home immediately. Both actions and sleep use an existing connection when available. If offline, Kobalt tries one silent reconnection and allows up to ten seconds total for connection, progress and annotations. This is independent of the periodic Wi-Fi option. Kobalt asks the firmware to keep the CPU awake until completion or the deadline. After the last caller finishes, Kobalt requests disconnection only if it started the radio and the user has not taken it over. The lock screen can appear immediately.
  - Returning to the same book checks PocketBook's saved position first, then uses **When you open a book**. Kobalt asks the firmware to stay awake during the opening sync. An upload still in progress finishes or times out before the opening check starts.
  - If a position choice is pending, Kobalt shows that choice first. It can show an older position if you kept reading on another device. Resolve the choice before checking for a newer position.
  - An in-flight upload finishes before the final attempt starts, within the same deadline. Unresolved remote conflicts are never overwritten during a final attempt. On Kobo, the sleep view can appear immediately while this bounded attempt briefly prevents CPU suspension.
  - If no connection is available, the saved position is retried when the book reopens or wakes. Closed books do not upload in the background.
- Sync now also works with automatic sync disabled.

## Choosing a synced position

- A different position from another device asks before moving by default. Turn on Jump ahead automatically in Automatic sync settings to apply a later position during automatic sync, including when it connects to Wi-Fi as you open a book. In Automatic sync mode, Sync now still asks before moving. Fully manual and Automatic sync ask about earlier positions. All modes ask if Kobalt cannot compare the positions.
- Kobalt resolves the remote chapter, its page in this device's layout and the source order on its engine worker, without moving the reader. The title says what happened: "You read further on another device" or "The synced position is behind you". The reported percentage does not decide direction.

- Smart sync compares different positions even when this reader saved the server position or has already seen it. The comparison shares the sync request's deadline. A cancelled or stale comparison cannot cause a write. If the reader moves before a pending jump can run, Kobalt asks before moving.

- A graph under the title shows where you are, where the sync would take you and which way.
  - A jump of 12 pages or fewer shows a row of pages: the current page has a thick outline, the synced page is filled and the pages between are gray.
  - A squared arrow goes up from the current page, across and down onto the synced page. A dashed line marks each chapter start among the pages.

- A longer jump shows a track with a hollow circle for here and a solid arrow to the synced position. Below a quarter of the book, the track covers only the jump and some pages around it, with dotted ends where the book continues. From a quarter of the book, it covers the whole book.

- Ticks on the track mark chapter starts.
  - Ticks closer than about 1 mm leave out the crowded ones. When the chapters are too dense for the track, nested contents show their top-level entries, such as the Books of War and Peace, and flat contents show no ticks.
  - The label above the arrow gives the pages and the number of chapter starts crossed, in this device's pages.

- From and To rows name both chapters with their percentages, to one decimal; the destination is bold, and From reads Same chapter when both are in one chapter.
  - With nested contents, each row names the parent entry under the chapter. Device and Synced rows follow a dotted rule. A long device name wraps to two lines and is then cut.
  - The sync time reads Today at, Yesterday at, or the date and time.
  - The percentages count the whole book. If the reading pages count only the main text of this book, a separate line above the buttons says so.

- Forward, Jump ahead is the bold action. Backward, Stay here is bold and focused, and Go back is the other action. Unresolvable positions show no graph, an unavailable chapter and the title Resume synced reading?, with Stay here and Use synced position. Missing device names or timestamps are stated as unavailable.

- Stay here keeps your place and immediately checks the server again. If the synced position is unchanged, Kobalt uploads your current position. If another reader has sent a new position, Kobalt checks it before proceeding. Dismissing the dialog leaves the choice unresolved. Jump ahead, Go back and Use synced position open the received CREngine position and save it locally. A choice from Sync now can appear over the Sync page. Other settings pages and reading tools defer the choice.

- An invalid position leaves the book readable and blocks automatic uploads for that position. In Automatic sync mode, Kobalt switches to Fully manual. If it cannot save the setting, it shows an account storage error and keeps the previous setting. Use Sync now to revisit the choice. Exact position compatibility with KOReader depends on both readers producing compatible document structures.

## Document matching and metadata

- Document matching defaults to Binary, using KOReader's partial-file MD5 algorithm. Use the same EPUB file on each device; renaming it does not change its sync identity.
- Choose Filename to match the MD5 of the exact UTF-8 filename, including case and extension. Different files with the same filename then share progress. Choose the same method on every reader.
- Changing the method clears the displayed last-sync timestamp and checks the selected identity on the next sync. It does not copy or merge progress between identities.
- On Android, Kobalt saves the original filename. Reimport older books to restore it. If the file provider supplies no name, choose Binary. If you enabled CrossPoint annotations, the next sync includes them without reopening the book.
- Progress sync transfers reading positions, percentages, the device name and a device identifier. It does not transfer books, bookmarks or annotations.
- Kobalt uploads an EPUB position with `/body/DocFragment[N]/body/` at its start, as KOReader writes it, and not with the `/body[1]/DocFragment[N]/body[1]/` that Blaze writes. Both name the same place. CrossPoint finds the chapter only in the first form. With the second form it places the position by paragraph count or percentage, which can be several pages off. Kobalt reads both forms and treats a position with or without `[1]` on a step as the same place, so the same position in another form does not ask before moving. Its own saved positions keep the Blaze form.
- Send document metadata is selected during CrossPoint setup. It starts off on other servers.
  - When it is on, each upload also sends the book's file name, title and authors, the same as KOReader's Send document metadata setting. A book without a title sends its file name without the extension as the title, as KOReader does.
  - Other missing values are left out. The official KOReader server ignores these fields; other servers can use them to name the book behind a document hash. The KOSync protocol cannot tell whether a server uses them, so the checkbox is always available.
  - The choice is saved with the account and applies from the next upload. Kobo-managed books hide it with the other KOSync controls. Local reading data remains available after signing out.

## CrossPoint annotations

Kobalt checks the server's bookmark API for version 2 after authentication. A redirect on the website does not prevent detection. When Kobalt recognizes CrossPoint Sync or you select it manually, it offers to sync annotations. For an existing account, Kobalt offers annotation sync once when it recognizes CrossPoint during a regular progress sync or when you open Settings → Sync. If you cancel, you can still select Sync highlights, notes and bookmarks in Settings → Sync → Device and sync options. The checkbox applies to all sideloaded EPUB and KEPUB books that can use KOSync. Kobo-managed titles and other formats keep their own styles.

Enable sync to share edits and deletions. Kobalt keeps solid and dotted underlines on this device. CrossPoint receives the passage and color. Other devices show a shaded highlight unless they already have their own style for it.

If you selected **CrossPoint Sync** manually, Kobalt switches to **Standard KOSync** and shows a warning when progress sync succeeds but the server lacks a compatible annotation API. Temporary server failures and rejected note edits leave annotation sync enabled. Local annotations remain available. To try again, open Settings → Sync → Account → Server type, choose CrossPoint Sync and enable annotation sync. An offline pause, a cancelled request, a skipped passage or a local save error does not change the server type.

Each book exchanges highlights, notes, bookmark positions and bookmark names with progress. Use the same file and document matching setting on each device. Pin icons stay on the device. Unpinning a synced bookmark keeps its name. If several local bookmarks share one sync position, Kobalt skips them until you remove the duplicates. If the page number of a new bookmark is still unknown, Kobalt leaves it on the device and tries again at the next sync.

Manual mode waits for Sync now. Automatic mode follows the progress schedule. Local edits remain in the book if the network is unavailable. Reopen the book or use Sync now to retry.

Kobalt checks incoming passages against the book. It skips a new or moved passage if it overlaps another highlight. While you edit a note or pin, Kobalt leaves that highlight or bookmark for the next sync after the editor closes.

If both copies of a note or bookmark name changed, Kobalt keeps the local edit and reports a conflict. This also applies when the first sync finds different text for an existing note or named bookmark. An automatic retry does not replace either copy. The toolbar reports conflicts without interrupting reading.

Open Settings → Sync → Review changes. If several items need review, select one by its passage or bookmark excerpt. If a version is too long to fit, tap Compare full versions. Switch between On this device and On the server to compare the full text. Each tab remembers its page until you dismiss the comparison. Close the reader to return to the comparison. Tap Keep beside the version you want, or tap Decide later. Kobalt checks both versions again before it applies the choice. If you close the book or a request fails, tap Sync now to refresh the list.

If one reader deletes a highlight while another moves it or edits its note, Kobalt leaves the edited highlight on that reader. The same applies to a deleted bookmark that someone renamed. If both readers move a highlight to different passages, each keeps its own selection. The comparison dialog only handles notes and names on matching items. Check both devices and copy the text you want to keep before removing an item.

The CrossPoint reader syncs highlighted passages without notes. You can edit notes in Kobalt and in the CrossPoint Sync web app. The server rejects a note edit if the passage changed since Kobalt last read it. Bookmark changes and highlight deletions have no such check on the server. If two devices change the same item during a sync, the last write can replace a newer edit.

CrossPoint accepts up to 4,096 UTF-8 bytes per passage or note and 128 UTF-8 bytes per bookmark name. Some characters use several bytes. You can save longer items locally. Shorten them to include them in the next sync. Check Settings → Sync for skipped items or errors. If items were skipped for different reasons, the message gives the count for each reason.

## Network connections and errors

- On Kobo Qt5 and Qt6, Sign in and Sync now use Nickel's interactive Wi-Fi connection workflow when needed.
  - Opening and waking use silent reconnect, which respects disabled Wi-Fi and Nickel's battery restrictions. Automatic connection preparation shares the attempt's ten-second deadline with the progress exchange.
  - Manual connection preparation pauses its connection timeout while Nickel is asking for permission, network selection or a password. The ten-second progress-exchange deadline starts after that preparation finishes. Cancel sync stops the connection wait and cancels a native workflow started by that attempt.
  - It does not cancel a connection started by another native caller. A usable local IPv4 connection permits a custom server even if Nickel's public internet check fails. Periodic reading checks and final close/sleep attempts use an available connection without reconnecting.
  - KOSync releases Wi-Fi after a silent sync if it turned the radio on. On supported Kobo firmware 4 devices, [Smart Wi-Fi power saving](../power-mechanisms.md#the-wi-fi-power-saver-rules-2-and-3) can also turn off an existing connection after the final sleep sync. KOSync does not start or subscribe to Kobo's full sync.

- On Kobo Qt5, sync resolves the server separately before sending each request.
  - This avoids waiting behind an older cancelled lookup in Qt's shared DNS queue. If the first lookup fails or takes more than one second, sync tries one fresh lookup within the same ten-second deadline.
  - This also applies to Sync now and uploads because no HTTP request has been sent yet. Closing, sleeping or cancelling prevents the lookup from starting a later request. HTTPS certificate checks remain enabled.

- Failed sign-in, position reads and uploads show the specific failure instead of a generic saved-locally message.
  - Messages distinguish name resolution, refused or closed connections, TLS trust or handshake failures, deadlines, HTTP rejection and incompatible responses. HTTP 401 asks the user to check credentials and account existence. HTTP 403 asks the user to check permissions.
  - A route error or redirect asks the user to check the URL and path prefix.
  - Kobalt does not forward credentials through redirects or disable certificate verification. Failed syncs keep the local reading position.

- When no connection is available, sync says so and asks the user to connect to Wi-Fi. This also applies when periodic sync waits for Wi-Fi or a final sync has no connection. No KOSync request is sent in these cases. A connection preparation deadline reports that no connection became available before the timeout.

- Kobalt accepts Grimmory's authentication and upload acknowledgements as well as the reference KOSync server's responses. For Grimmory, use the server URL ending in `/api/koreader` and the credentials configured in its KOReader settings. Enable sync there and use Binary document matching with the same book file in Grimmory's library.

- For a book without server progress, Kobalt accepts the reference server’s empty HTTP 200 response, the exact HTTP 404 JSON object `{"status":"not found"}` used by compatible servers and Grimmory's specific no-progress error.
  - It can then upload the first position. Other 404 responses, including a book missing from Grimmory's library, remain errors, so an invalid server route cannot start an upload. A recognized absent-progress response does not bypass an unresolved position choice.
  - See the [progress API contract](../validation/kosync.md#progress-api-contract) for response rules and regression checks.
