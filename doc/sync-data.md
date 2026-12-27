# Sync data

This document describes the reading data that Kobalt exchanges with Nickel on Kobo, what Nickel then sends to Kobo's servers or to a server that replaces them, such as BookOrbit or Grimmory, and how this compares with Nickel's own reader. It lists the mechanism for each item: the Nickel function that Kobalt calls, the source file, the moment and the conditions. Kobalt's own KOSync exchange is a separate mechanism, described in its own section at the end. Update this document in the same change as the code it describes.

Firmware 4.x runs the Qt 5 package (`src/hosts/kobo/nickel-qt5/`). Firmware 5.x and 6.x run the Qt 6 package (`src/hosts/kobo/nickel-qt6/`). Shared Kobo code is in `src/hosts/kobo/common/`. Firmware details that come from a specific version name that version. Recheck them when a new firmware changes behavior.

## Overview

| Data | Where Kobalt keeps it | What Kobalt writes to Nickel | What Nickel uploads |
| --- | --- | --- | --- |
| Reading position | Its own profile, after every page | `ChapterIDBookmarked`, `DateLastRead`, at lifecycle boundaries | `CurrentBookmark.Location` in the reading state |
| Book percentage | Its own profile | `___PercentRead` | `CurrentBookmark.ProgressPercent` |
| Chapter progress | Not stored | `CurrentChapterProgress` | `CurrentBookmark.ContentSourceProgressPercent` |
| Read status | Its own profile (finished state) | `ReadStatus`, `FirstTimeReading`, `ReadStateSynced` | `StatusInfo.Status` |
| Time estimates | Its reading pace | `RestOfBookEstimate`, `CurrentChapterEstimate` | `Statistics.RemainingTimeMinutes` |
| Reading time | Its reading history | `TimeSpentReading` | `Statistics.SpentReadingMinutes` |
| Reading sessions | Its reading history | Nickel's session calls and events | `OpenContent` and `LeaveContent` analytics events |
| Bookmarks, highlights and notes | Its own profile | Nothing | Nothing |

KOSync is not part of this exchange; see [KOSync: a separate sync mechanism](#kosync-a-separate-sync-mechanism).

## When Kobalt writes

Kobalt saves the position in its own profile while the user reads. It writes to Nickel only at lifecycle boundaries, never on a page turn:

- When a book opens: the reading status only (`NativeProgress::markReading`).
- Before sleep, before USB export, at power-off and when the book closes: the full progress write (`NativeProgress::write`). The same transaction ends Nickel's reading session and adds its reading time, as Nickel's reader does; see [Reading time](#reading-time).
- A reading session starts when a book is shown or the device wakes, and ends at sleep or close.

The page turn must never wait for storage. All writes to Nickel's database use Nickel's own functions, on Nickel's interface thread at these boundaries, or on Nickel's event thread for events. See [the main-thread guard](validation.md#main-thread-guard) for the declared waits.

## What Kobalt reads from Nickel

`NativeProgress` (`src/hosts/kobo/common/native_progress.h`, `nickel-qt5/native_progress.cpp`, `nickel-qt6/native_progress.cpp`) reads the book row on a separate read-only SQLite connection with a 100 ms busy timeout: `ContentID`, `ChapterIDBookmarked`, `DateLastRead`, `ReadStatus`, `___PercentRead`, `ReadStateSynced`, `FirstTimeReading`, `RestOfBookEstimate`, `CurrentChapterEstimate`, `CurrentChapterProgress` and, on Qt 6, `___NumPages`.

It checks for a changed committed position after Nickel's signals: the sync manager's `finished()` and `userProfileUpdated()`, and USB `doneProcessing()` and unplug. When these signals are connected, the read when a book opens counts as the first check (`NativeProgress::readOpening`). It clears the pending change before its query, so a signal that arrives during or after the read starts a check. A failed opening read leaves the first check pending. While the reader is open, the storage worker reads the committed row. The interface thread decodes the position when the result arrives. A newer sync notification or lifecycle read or write supersedes an outstanding poll. A signal that arrives while the device sleeps is checked at wake. Only when these signals cannot be connected does a one-minute check repeat it, and Kobalt logs `native-progress-signals-unavailable`. If another device moved the position, the reader asks before it moves (see [Progress sync](reader/sync.md)).

On open and wake, `NativeProgress::requestBookmark` checks `BookmarkSyncManagerBase::syncReadingState` for books that use Kobo sync. It calls `SyncManagerBase::getBookmark` on Nickel's sync manager. Nickel contacts its configured server for this book. This works independently of a full library sync. Sideloaded books and Tolino skip this request.

Nickel delivers the reply through `bookmarkRequestSuccess(Volume)`. This signal does not commit the bookmark to Nickel's database. Kobalt decodes the returned volume and offers a different position only if it belongs to the open book and is newer than the saved position. Until the reader chooses, Kobalt protects the reply from writeback. The next save still checks the committed row under Nickel's lock.

## What Kobalt writes to Nickel

### Reading status at opening

`NativeProgress::markReading`, both packages. Under Nickel's transaction (`DatabaseAdapter::beginTransaction`), `VolumeManager::updateFields` sets `ReadStatus = 1`, `FirstTimeReading = false`, `ReadStateSynced = false` and `HideFromHomePage = false`, as Nickel's `updateReadingStatus` does on firmware 4.46 and 6.0. On firmware 6, reopening a Kobo Stack book already marked as reading preserves its sync flag. For a sideloaded book on Kobo, Kobalt checks the row in the same transaction. If all the fields it would set already match, it commits without calling `updateFields`. This avoids a redundant volume change notification. An unknown flag still requires a write. Opening does not change the position, the percentage, the estimates or `DateLastRead`. It runs once, before the reader takes input, and does not retry.

### Position and progress

`NativeProgress::write`, both packages. The sequence:

1. Stop if a USB, power or progress transition is unresolved (`NativeLifecycle::nativeProgressSaveAllowed`).
2. Convert the position to Nickel's format. Qt 5 uses `nickel_qt5::stored` (`src/hosts/kobo/nickel-qt5/native_location.*`). Qt 6 uses `ContentLocation::create` and checks the result with `ContentLocation::toTENGString`. For a Stack position, TENG returns only the CFI. Kobalt also checks that `toString` retains the full chapter path and CFI.
3. Set the connection's busy timeout to 0 (`NativeDatabaseWait`), so a busy database fails at once instead of blocking. Begin Nickel's transaction. If either fails, keep the local position and report "Nickel database is busy". Sleep and close try again every 100 ms for up to 2.5 seconds before they report it, and the interface thread stays free between attempts.
4. Compare the stored row with the progress Kobalt read before. If another writer changed it, stop.
5. Load a fresh `Volume` with `VolumeManager::getById` and set the fields through Nickel's setters:
   - Position and `DateLastRead`: `VolumeManager::updateBookmark`. The time is the current UTC time, at least one second after the previous stored time. Nickel stores it in whole seconds, as `YYYY-MM-DDTHH:MM:SSZ`.
   - `ReadStatus`: `Content::setReadStatus`, 1 while reading, 2 when finished.
   - `___PercentRead`: `Content::setPercentRead`, the same book percentage that Kobalt shows, counted as Nickel's reader does: the page on screen counts as read and the result rounds down, so page 1 of 83 is 1 and page 82 is 98. On firmware 4 it stays at 99 while reading, as Nickel's reader does; firmware 5 and 6 store 100 on the last page. Finished books store 100.
   - `FirstTimeReading`: `Content::setFirstTimeReading(false)`.
   - `RestOfBookEstimate` and `CurrentChapterEstimate`: `Volume::setRestOfBookEstimate` and `Volume::setCurrentChapterEstimate`, in seconds, 0 when finished. Only when Kobalt has a reading pace.
   - `CurrentChapterProgress`: `Volume::setCurrentChapterProgress`, a fraction from 0 to 1. Nickel's reader computes it as (page in chapter − 1) / pages in chapter, and so does `wordEstimates::chapterProgress` (`src/reading/word_estimates.h`). Text before the first table-of-contents entry counts as its own chapter. An unknown layout writes nothing.
6. Read Nickel's values back with `Volume::getDbValues`, and write only the changed fields with `VolumeManager::updateFields`.
7. Commit, then read the row again on the separate connection and compare every written field. If anything differs, refresh Nickel's cache and report that persistence could not be verified. The local position stays.
8. Ask Nickel to upload: if `BookmarkSyncManagerBase::syncReadingState` allows it, `BookmarkSyncManager::sendBookmark`. Nickel decides eligibility, network and power. This is not proof that the server received it.

When a supported book has no mapped position, Kobalt writes the last-read date, status, percentage and available estimates without replacing the native bookmark. This includes store KEPUBs on Kobo. Tolino refuses an unmapped position before entering a native transaction, preserving its bookmark metadata and sync flag. On Kobo, the activity-only save preserves the sync flag and skips step 8. The verified activity-only result acknowledges the unchanged bookmark with the new date; Kobalt retains its exact position locally. Store-server reconciliation of this fallback remains unverified.

On Qt 5, step 5 also writes the current chapter's own row for a KEPUB book, as Nickel's firmware 4 reader does at sleep and close. At open, Kobalt reads the OPF path. At save, it looks up the exact chapter ID, `<book>!<OPF folder>!<path from the OPF>`, on the transaction connection and checks the owning book and `ContentType` 9. A sideloaded ID uses the device path without `file://`. If the row exists, Kobalt calls `ShortcoverManager::updatePercentRead` with floor(page in chapter ÷ chapter pages × 100), inside the same transaction. Unlike `CurrentChapterProgress`, this counts the current page as read: page 5 of 9 stores 55 on the chapter row and 0.444 as `CurrentChapterProgress`, as Nickel's firmware 4 reader does. It skips this when the book is finished. Nickel's firmware 6 reader does not write that row: at close it works out the current chapter and its progress, then saves only the book row (`ReadingView::saveProgress` passes them to `updateContentLocation`, which does not use them, and nothing calls `updatePercentRead`). Kobalt's Qt 6 build does the same.

### Recent book at close

`NativeProgress::markRecent`, both packages, once when the book closes, after the final progress write. It calls `ActivityManager::makeRecentBookActivity(content ID, database, true, true)`, as Nickel's reader does when a book closes: it creates or updates the book's `RecentBook` row in the `Activity` table with the current local time, and notifies Nickel's Home screen. It uses a busy timeout of 0 and skips the write if the database is busy.

### Reading time

`NativeReadingSession::endIn` and `endNow` in `native_reading_session.cpp`, both packages. Nickel's reader ends its reading session and saves the reading time in the transaction that saves the progress, on the interface thread: `ReadingView::leavingReadingExperience` runs `BEGIN IMMEDIATE`, `EventEngine::endReadingSession`, `Volume::save` with `TimeSpentReading`, and `COMMIT`. Kobalt does the same. The progress write (`NativeProgress::write`) calls `endIn` on the Volume it saves: it ends Nickel's session, which returns the session's seconds, and adds them with `Volume::setTimeSpentReading`. A delta of 24 hours or more is not added. When a boundary writes no progress, for example a sleep with an unchanged position or a book whose position Kobalt does not map, `endNow` does the same in a short transaction of its own. When the transaction does not commit, the seconds stay with the session and the next progress write or `endNow` adds them.

A stop pauses the session and writes nothing. Nickel's session stays open while the reader is hidden, for example under a Nickel dialog, as it does under a dialog in Nickel's own reader. Only a close, sleep, USB export or power-off ends it, including a sleep while Nickel's browser covers the hidden reader. A reader disposed without a final save, after authorization is lost or with Quit without saving, ends Nickel's session too, but writes no reading time.

Nickel's event thread runs with idle priority: Nickel starts it with `QThread::IdlePriority`, which Qt maps to `SCHED_IDLE` on Linux. It gets the processor only when no other thread needs it, so while the device is busy a write there can take seconds while using milliseconds of processor time, and no busy timeout catches that. Kobalt runs no write there and never waits for that thread. `endReadingSession` only queues the session's events to it. Because Kobalt calls `endReadingSession` inside its transaction, the event thread's insert into `Event` waits for Kobalt's commit; it cannot hold the database while the progress write begins. The start of a session is different. The event thread writes its events (types 46, 3 and 1020) after the book opens, while the device is busy laying it out, and can hold the database for more than a second. On a Clara BW, a close 0.6 seconds after War and Peace opened found the database busy, while the `Event` rows of that start were written over the next two seconds.

### Reading sessions and events

`NativeReadingSession` (`native_reading_session.cpp`, both packages) reports sessions through Nickel's event engine, as Nickel's own reader does:

- Start: `EventEngine::startReadingSession(volume, state, {ViewType: ReadingView})` with the current percentage, then the event `readerShown`.
- Page turn: the event `pageTurned` with `wordsRead`, the estimated words on the page just left. The volume comes from one `VolumeManager::getById` for each reading interval, repeated after Nickel's sync, account or USB signals.
- End: the event `readerHidden` and `EventEngine::endReadingSession` with the current percentage and position. The order differs: Qt 6 sends `readerHidden` before ending the session, Qt 5 after, matching each firmware's reader.

Nickel turns the start and end into the analytics events `OpenContent` and `LeaveContent`. `LeaveContent` carries the progress at the end of the session, `SecondsRead`, `PagesTurned` and `IdleTime`. Nickel adds title, author, content type and format, `Origin`, `Monetization` and `ViewType`.

Nickel keeps these events in memory until `EventEngine::savePendingEvents` writes them to the `AnalyticsEvents` table. Nickel saves the buffer on a three-second timer, when a sync submits analytics, and at shutdown, which covers power-off, reboot and USB connection. Sleep does not save it; the events stay in memory. Nickel's own reader never saves the buffer when a book closes, and Nickel never calls `EventManager::flush`. Kobalt does the same. Earlier versions saved the buffer themselves on Nickel's event thread after a session started and after it ended, and the close waited for that save, which could take more than seven seconds during a sync.

### Native page history

The optional `Event::setExtraData` hook in `src/hosts/kobo/common/native_event_history.cpp` limits the page samples in type 46 events. At 10,000 samples, it removes the oldest paired `eventTimestamps` and `wordCounts` entries. It retains at least 5,000 samples, including the whole session that crosses that boundary. A session can therefore keep the history above either limit. Missing, malformed or ambiguous boundaries leave the history unchanged.

The hook runs only on Nickel's event thread. It uses the decoded map that Nickel is already updating, reads session markers through Nickel's transient cache, and lets the normal event save persist the result. It does not write the database separately. Both Nickel's reader and Kobalt use this path while the hook is installed. Calls on the main thread or another worker pass through unchanged.

All type 1020 and 1021 session markers remain. The hook changes neither `Event.count` nor reading seconds, session totals, current-session counters or unknown fields. Reading totals and session analytics therefore retain their existing source data. Pace estimates use the retained recent samples, so they can change when older samples are removed. Restart needs no migration or additional recovery state: the saved event is still in Nickel's existing format.

## What Nickel uploads

### Reading state

During a sync, or after `sendBookmark`, Nickel sends `PUT {api_endpoint}/v1/library/{id}/state` for books that its sync carries. From the fields above:

- `CurrentBookmark.Location`: the source file and span from `ChapterIDBookmarked`. Firmware 6 drops the character offset.
- `CurrentBookmark.ProgressPercent`: `___PercentRead`.
- `CurrentBookmark.ContentSourceProgressPercent`: floor(`CurrentChapterProgress` × 100). Firmware 4.46 and 6.0 also show it on the statistics screen.
- `Statistics.SpentReadingMinutes` and `RemainingTimeMinutes`: from `TimeSpentReading` and the estimates.
- `StatusInfo.Status`: `Reading` or `Finished`.

`ReadStateSynced` goes back to true once Nickel has uploaded. Sideloaded books (`file:///` content IDs) have no reading state on Kobo's cloud.

### Session analytics

Nickel uploads `AnalyticsEvents` rows only during a sync, as `POST {api_endpoint}/v1/analytics/event` (`SubmitAnalyticsEventsCommand`). `api_endpoint` is the Nickel setting written at sign-in, not a resource from the server's `/v1/initialization` answer.

On firmware 4.46, Nickel drops `OpenContent` and `LeaveContent` when it creates them, before any save, in these cases:

- Sideloaded mode (`ApplicationPreferences/SideloadedMode`), parental control, or the setting `StatsTrackingEnabled` set to false.
- `PrivacyPermissionsManager::analyticsEnabled` is false. It is true when the setting `kobo_privacyCentre_url` is empty. When that URL is set, from the `kobo_privacyCentre_url` resource of the initialization answer, it is true only if the user's privacy permissions, from the user-profile sync, contain `analytics.platform.features`.

A replacement server that sets `kobo_privacyCentre_url` but does not give the user that permission therefore receives no session analytics, with Nickel's own reader as well as with Kobalt. These rules have not been checked on firmware 6.

Sync servers use this data differently. BookOrbit makes a reading session from each `LeaveContent` and the `OpenContent` before it for the same book (duration from `SecondsRead`, progress change from the two `progress` values), and ignores the other metrics. Grimmory accepts the analytics upload and discards it; it uses the reading state's `ProgressPercent` and `Location`.

## Nickel's own reader compared with Kobalt

These tables compare what Nickel's own reader and Kobalt write and send for the same reading: open a book, turn pages, add a bookmark and a highlight, sleep, wake, turn pages, close and sync. They come from database and upload comparisons on firmware 4.46.23836 (Qt 5) and 6.0.279225 (Qt 6), with a sideloaded KEPUB and a store book from a local sync server. Firmware 5.x was not compared. Positions differ between the two readers only because their page layouts differ.

### Qt 5, firmware 4.x

| Moment and data | Nickel's reader | Kobalt |
| --- | --- | --- |
| Open: book row | `ReadStatus` 1, `FirstTimeReading` false, `ReadStateSynced` false. No `DateLastRead`. | The same, except that reopening a Stack book already marked as reading preserves its sync flag. |
| Open: chapter rows | `WordCount` on every chapter, at the first open, counted on a worker thread from the book file (KEPUB only) | Nothing; see below |
| Page turn | No database write; `pageTurned` event | The same |
| Sleep and close: book row | `ChapterIDBookmarked` (`path#kobo.X.Y`), `DateLastRead` (UTC, whole seconds), `___PercentRead`, `RestOfBookEstimate`, `CurrentChapterEstimate`, `TimeSpentReading`, `CurrentChapterProgress` | The same columns, in the same formats |
| Sleep and close: current chapter row | `___PercentRead`, KEPUB only | The same |
| Close: `Activity` | Inserts a "recent book" row for a sideloaded book; updates its `Date` for a store book | The same |
| Bookmark or highlight | A `Bookmark` row at once (`epub/...#kobo.X.Y` paths, `Type`, `Color`, `Text`, `ChapterProgress`, `ContextString`); `PATCH .../annotations` at sleep | Nothing; kept in Kobalt's profile |
| Reading state upload | `PUT .../state` at sleep and at close | The same moments and fields |
| Session events | `OpenContent` and `LeaveContent` with `ContentFormat`, `ContentType`, `Monetization`, `Origin`, `ViewType`, `author`, `progress`, `title`; `LeaveContent` adds `IdleTime`, `PagesTurned`, `SecondsRead` | The same fields; `readerHidden` after the session ends |
| Never written | `LastTimeStartedReading`, `___SyncTime` | The same |

### Qt 6, firmware 5.x and 6.x

| Moment and data | Nickel's reader | Kobalt |
| --- | --- | --- |
| Open: book row | Status fields as on Qt 5, plus the book's `WordCount` and `metaDataJson` | Status fields only |
| Open: chapter rows | `WordCount` on every chapter, at the first open | Nothing |
| Page turn | No database write; `pageTurned` event | The same |
| Sleep and close: book row | As on Qt 5; `ChapterIDBookmarked` adds a character offset (`path#kobo.X.Y:offset`) | The same columns, in the same formats |
| Sleep and close: current chapter row | Nothing; only the book row is saved | The same |
| Close: `Activity` | As on Qt 5 | The same |
| Bookmark or highlight | A `Bookmark` row at once, with `:offset` paths and a `!!` content ID; `PATCH .../annotations` at the next sync | Nothing; kept in Kobalt's profile |
| Reading state upload | `PUT .../state`, observed at the next sync; the uploaded position drops the offset | `PUT .../state` at sleep and at close; the same fields, also without the offset |
| Session events | As on Qt 5 | The same fields; `readerHidden` before the session ends, as Nickel's Qt 6 reader does |
| Never written | `LastTimeStartedReading`, `___SyncTime` | The same |

### What the differences mean

- Kobo's cloud and replacement servers receive the same reading state and the same session events from both readers. `ContentSourceProgressPercent` is now the same as well; before Kobalt wrote `CurrentChapterProgress`, Kobalt's uploads always carried 0.
- Highlights and notes never reach Nickel's `Bookmark` table. Nickel's fields are not compatible with Kobalt's annotations, so this is deliberate.
- Kobalt does not count chapter words at opening. Nickel uses those counts for its own time estimates, which Kobalt writes itself. Nickel counts them by parsing the whole book the first time its own reader opens it; doing that at every Kobalt opening would cost time and power.
- On Qt 6, the observed upload moment for Nickel's reader came from a run that started from a different reading state than Kobalt's run. Treat that one difference as unconfirmed.

## Qt 5 and Qt 6 implementation differences

| Item | Qt 5 (firmware 4.x) | Qt 6 (firmware 5.x and 6.x) |
| --- | --- | --- |
| Position conversion | `nickel_qt5::stored` and `nickel_qt5::chapter` | `ContentLocation::create` and `toTENGString` |
| Stored position | `path#kobo.X.Y` | `path#kobo.X.Y:offset` |
| `updateBookmark` | `VolumeManager::updateBookmark(Volume&, QString, int, QDateTime)` | The same with a page number, used for Tolino |
| Tolino devices | Progress writeback refused | Writes the page count (`Content::setNumPages`) and checks Tolino's bookmark row |
| Cached time check before writing | Accepts the stored time with or without milliseconds | Compares whole seconds |
| `readerHidden` | After `endReadingSession` | Before `endReadingSession` |

## Books that Nickel's sync carries

A book whose Nickel content ID is not a `file:///` path came through Nickel's sync: a Kobo store book, a Kobo Cloud upload or a book from a replacement server such as BookOrbit or Grimmory. `ReadingBook::usesNativeCloudSync` is true for it. Kobalt leaves the position exchange to Nickel for these books. On Qt6, the native Kobo Cloud volume flag identifies the copy for the Sync tab and excludes it from KOSync. USB-sideloaded copies keep their local file identity and remain eligible for KOSync.

## Verification

- `model.chapter-progress`: the chapter-progress formula.
- `platform.native-progress` and `model.reading-progress`: progress signals and position rules.
- `lifecycle.closeWritesPositionBeforeNativeTime` and `lifecycle.sleepWritesPositionBeforeNativeTime`: the progress write comes before the reading-time finish at close and sleep, and the failure handling of both. The Kobo session itself runs only on Nickel; check it on Kobo devices running firmware 4 and 6.
- `pewter.event-history`, in both Kobo SDKs: the 10,000 trigger, whole-session retention, malformed histories, preserved fields and event-thread guard.
- `pewter.progress`, in both Kobo SDKs: the status at opening, bookmark requests and replies, the position and progress write, the recent book at close, and their failure paths, as described above. It runs the firmware adapters against [pewter](validation/kobo.md#pewter-the-fake-nickel), a fake Nickel, with `bash cmake/kobo/build.sh qt5 --check` and `qt6 --check`.
- Firmware behavior, such as the upload format and the analytics conditions, cannot be checked by the native tests or pewter. Check it on a device or an emulated Nickel after a firmware or code change, against a local sync server: the per-book `GET .../state` on open and wake, the choice for a newer position, the stored row after sleep and close, the `PUT .../state` body, and the `AnalyticsEvents` rows and their upload.

When a Nickel symbol that Kobalt resolves at run time is missing on a new firmware, the matching write is skipped or refused. The required ones are listed in each `Api::ready()` in the native files. Optional ones, such as `Volume::setCurrentChapterProgress`, are checked where they are used.

## KOSync: a separate sync mechanism

Kobalt uses the KOSync protocol on Kobo, Kindle, PocketBook, Android and desktop. It is used only for books that Nickel's sync does not carry.

### What is sent

Kobalt signs in with `GET /users/auth` and sends the same credentials with sync requests. After successful sign-in, it saves them in [`kosync.json`](storage/sync-and-android.md#kosync-account).

- Standard KOSync sends the username in `x-auth-user` and a reusable MD5 hash of the password in `x-auth-key`. HTTPS is the default. HTTP sends the credentials and all sync data without encryption.
- Calibre-Web Basic authentication requires HTTPS. Kobalt encodes `username:password` in Base64, adds the `Basic ` prefix and saves the result. It sends this value in the `Authorization` header. Anyone who can read the saved value can recover the password.

Kobalt reads the server's position with `GET /syncs/progress/{document}`. Each `PUT /syncs/progress` upload includes these fields:

- `document`: the book's identifier. By default this is an MD5 hash of parts of the file. With filename matching, it is the MD5 hash of the file name.
- `progress`: the position in the book, as a CREngine XPointer. For an EPUB book it starts with `/body/DocFragment[N]/body/`. See [Progress sync](reader/sync.md#document-matching-and-metadata).
- `percentage`: how far into the book, from 0 to 1.
- `device`: the device name, for example "Kobo Libra Colour (Kobalt)".
- `device_id`: a random identifier for this installation.

**Send document metadata** adds a `metadata` object to the progress upload when values are available. It can contain the file name (`filename`), title (`title`) and authors (`authors`). [Deferred Android uploads](storage/sync-and-android.md#android-deferred-kosync) omit metadata if it makes the job too large.

When you first set up [CrossPoint Sync](reader/sync.md#crosspoint-annotations), Kobalt selects both **Send document metadata** and **Sync highlights, notes and bookmarks**. You can turn either off before confirming. Annotation sync uses separate requests for eligible EPUB and KEPUB books:

- `/api/v1/clippings/{document}` exchanges highlighted text, its location, chapter, creation time, color and notes. Kobalt sends note edits with `PATCH /api/v1/clippings/{document}/{id}`.
- `/api/v1/bookmarks/{document}` exchanges bookmark positions, percentages, excerpts and names.
- Both use item identifiers to sync edits and deletions.

### Where it lives in the code

- `src/sync/kosync.*` manages the account and decides which requests to send.
- `src/sync/kosync_transport.*` handles server discovery, requests, retries and cancellation.
- `src/sync/kosync_position.*` normalizes positions for upload and comparison.
- `src/sync/kosync_progress.*` identifies documents, encodes and reads progress, and resolves conflicts.
- `src/app/reader/controllers/kosync_controller.cpp`: when the reader syncs.
- `src/hosts/kobo/common/native_sync_network.*`: on Kobo, how the connection is made through Nickel's Wi-Fi.
- `src/hosts/kindle/network.cpp`: how Kindle checks for a Wi-Fi connection and restores the radio after a silent sync.
- `src/reading/clipping_ranges.cpp` prepares CrossPoint highlight and bookmark uploads.

### How it touches Nickel

KOSync writes nothing to Nickel's database itself. When a KOSync exchange moves the reader to another position, that position reaches Nickel through the normal position write described above, at the next sleep or close.
