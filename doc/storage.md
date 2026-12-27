# Storage compatibility

Kobalt keeps saved reading data apart from disposable caches. Storage formats have their own versions. They do not follow app releases.

## Rules

- Never change a format version only because the release version changed.
- Each host chooses the profile directory and can override the default reader settings file in `storage::Paths`. On Kobo, profile paths are relative to `.adds/kobalt/userdata/`. See [Kobo updates](reader/kobo-ota.md) for the move from the older layout.
- The installed program and alternate runtimes share `applications/kobalt/profile/` on PocketBook and `kobalt/data/` on Kindle. The updater writes `.reader-build` there after launch checks and before database access. It holds the original build and the last confirmed build as two positive decimal numbers separated by a space. An older reader with this check refuses to open a newer profile. A missing file allows the first upgrade from a legacy installation. Readers that predate this check cannot enforce it.
- On PocketBook, a download alone does not change the active reader. After a successful save, Kobalt records the candidate in `applications/kobalt/.ota-<original build>/state` and starts it in the same task.
- JSON files use UTF-8. Writes use `QSaveFile`, so a file is only replaced by a complete new file.
- A compatible optional field keeps the current format version. Older records load with an explicit default for it.
- Edits keep the supported optional fields of a record.
- A change to required fields, their meaning or their location needs a new format version, a migration that keeps user data, and regression tests.
- Never overwrite or delete unsupported or damaged saved data. Profile preparation moves unusable files into `backups/` and starts from defaults. Other reads reject the file and leave it in place.
- Do not assume that older builds keep unknown fields or can safely write newer schemas. The area files say what older builds do where it is known.
- Cache invalidation rebuilds disposable data only. It never clears settings, bookmarks, annotations or reading history.
- Saved data never goes in a cache directory.

## Saved-data versions

| Data | Version |
| --- | --- |
| Reader settings (`settings.json` on Kobo, `reader-settings.json` by default) | `schema: 1` |
| Kobo battery history (`battery.sqlite`) | `PRAGMA user_version = 3` |
| Legacy battery history (`battery-usage.json`) | `schema: 1` |
| `kosync.json` | `schema: 1` for standard KOSync, `schema: 2` for Basic authentication |
| `kobalt.sqlite` | `PRAGMA user_version = 4` |
| Book records (`book_state`) and `profile_state` records | format 1 |
| Legacy JSON book state | `schema: 1` |
| Legacy JSON bookmarks and highlights | `version: 1` |

Cache versions change independently. See `cmake/cache-policy.cmake` for the rendering policy and [Disposable caches](storage/caches.md#compatibility-keys) for the EPUB and Markdown parser formats.

### Battery history

On Kobo, `.adds/kobalt/userdata/battery.sqlite` stores device history separately from `kobalt.sqlite`. It has application ID `KBAT` and schema version 3. Each read or save opens a named SQLite connection on a worker and closes it before returning. A save uses one transaction for all tables. There is no separate application log.

| Table | Contents | Retention |
| --- | --- | --- |
| `battery_samples` | Session ID, sequence, UTC milliseconds, percentage, activity, external power state and a flag for a gap before the observation | 30 days |
| `battery_hourly` | UTC hour start, milliseconds observed on battery, percentage points used and reading milliseconds. A missing reading duration is unknown. | 90 days including the oldest partial hour |
| `battery_totals` | Elapsed milliseconds, fractional percentage points per activity and the portion of standby counted separately in older records | Lifetime |

Kobalt can read version 2 without changing it. The first save upgrades the database in the same transaction as the checkpoint. Kobalt keeps the original standby totals because those records do not identify the visible screen. The new `separate_ms` column preserves that time when Kobalt combines old and new totals. Version 2 samples have no gap flag. Kobalt can still identify session boundaries. Older versions of Kobalt that only support version 2 cannot read or update version 3.

New databases use 512-byte pages to limit writes for small batches. Existing databases keep their page size. Kobalt checks retention on the first save of a session, after USB storage release and on the first save of each new UTC day. Expired rows can remain until that check. During a session, elapsed boot time limits how far the retention cutoff can advance if the wall clock jumps forward. A backward clock correction does not discard unsaved hours.

The current Nickel process has a unique session ID. The first batch combines the previous totals and hours with the archive (empty session ID). Subsequent batches update only changed totals and hours and append new samples. Sample sequence numbers increase within a session and can have gaps. Only a successful commit advances the saved revision. A late percentage drop can update hours that Kobalt saved earlier. After USB storage access, Kobalt compares the retained session rows with the database and replaces only missing or changed rows. This also repairs an older copy of the same session.

Opening Battery information loads previous sessions on the battery worker. A refresh in a different UTC hour reads the archive again. The query skips future hours before it selects the most recent records. Kobalt adds the current session totals from memory once. The graph reads up to 4,096 samples from the last 24 hours, including one earlier sample to clip an interval that crosses the start. Live samples replace saved ones from the same time onward. No table stores book identifiers. See [Battery use on Kobo](power-mechanisms.md#battery-use-on-kobo) for when Kobalt saves.

If the database is missing, Battery information can still read the old JSON file. The first save imports its totals and optional hourly readings into a temporary database and renames it after the transaction commits. The JSON file stays unchanged. Kobalt ignores it once the database exists. If the legacy file is damaged, unsupported or larger than 64 KiB, Kobalt skips creation. A foreign application ID or an unsupported database version also blocks writes.

## Storage areas

Read only the file for the area you change.

| File | Covers |
| --- | --- |
| [Settings](storage/settings.md) | Reader and Library preferences, retired keys, Kobo `config.json` |
| [Book state](storage/book-state.md) | Per-book checkpoints, `main_text_marks`, `image_views`, `page_estimate`, sleep privacy |
| [Annotations and words](storage/annotations.md) | Bookmarks, pins, custom pin SVGs, highlights, notes, saved words, annotation exports |
| [Database and recovery](storage/database.md) | `kobalt.sqlite`, the profile connection, durability, backups, reading sessions, migration, `backups/` recovery |
| [Disposable caches](storage/caches.md) | Blaze parsed books, rendering policy, layout snapshots, sleep backdrops, preset previews, retired caches |
| [Sync and Android storage](storage/sync-and-android.md) | `kosync.json`, Android preferences, resource folders, deferred KOSync |
