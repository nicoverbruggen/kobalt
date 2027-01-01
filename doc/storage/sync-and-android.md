# Sync and Android storage

## KOSync account

`kosync.json` holds the optional KOSync account, apart from book data and caches. Standard KOSync uses schema 1. Basic accounts use schema 2.

- It holds the server URL (HTTP or HTTPS), the username, a reusable authentication key, a persistent device ID and the sync mode.
- For standard KOSync, the key is the MD5 derived from the password. For Calibre-Web Basic authentication, the key is the Base64-encoded username and password after a `Basic ` prefix. Base64 is reversible. Where supported, use a revocable app password. Basic credentials require an HTTPS URL.
- Successful Basic sign-in upgrades the account to schema 2 and keeps its device ID and settings. Signing out removes the credential and writes schema 1 again. An older Kobalt build moves a schema 2 account into profile backups.
- A missing file means signed out. An empty server URL is valid only when signed out. Signing out clears the key.
- Writes are atomic and ask for owner-only permissions where the file system allows it. Kobo's FAT profile stays readable over USB. This is a profile file, not a system credential store.
- Invalid or unsupported files block writes and stay as they are. Profile preparation moves invalid JSON and unsupported schemas into `backups/`.
- Copying the file also copies the device ID. Sign in on each device instead.

Optional fields survive account edits in both schemas.

A detected CrossPoint Sync account uses `server_system` equal to `crosspoint`. A missing `crosspoint_sync_v2` means Kobalt has yet to offer annotation sync. Showing the prompt stores `false`. Only confirmation sets it to `true`. Turning annotation sync off stores `false` so the prompt does not repeat. Ignore the old Mac prototype option and remove it on the next account write. Signing out or changing accounts clears the choice. See [annotation storage](annotations.md).

| Field | Values | Default | Notes |
| --- | --- | --- | --- |
| `http_headers` | Object | absent | The saved server URL and a list of name/value pairs in `pairs`. Values are stored in plain text. Ignore them if the URL changes. Signing out removes them. Android reads them from this file, never from queued jobs. |
| `setup_pending` | Boolean | absent | The reader saved credentials but has not received confirmation. It writes `automatic` as false so Android jobs also stay paused. Confirmation or sign-out removes the setup fields. |
| `setup_annotations` | Boolean | `true` | Proposed annotation choice during setup. This does not grant consent. |
| `setup_automatic` | Boolean | absent | The proposed automatic mode while setup is pending. Otherwise the two manual modes use `manual_smart_sync`. |
| `server_type` | `crosspoint`, `kosync` | absent | A manual choice skips detection. Standard KOSync clears the annotation choice. Auto-detect removes this field. |
| `crosspoint_fallback` | Boolean | absent | A failed manual CrossPoint exchange switched the account to standard KOSync. Remove this flag when the reader dismisses the warning. |
| `server_system` | Text | none | The product selected manually or identified at sign-in, after progress sync or when opening Sync settings with a saved account. Unknown values use the generic KOSync label. |
| `last_sync` | UTC ISO 8601 | none | See [Last sync time](#last-sync-time). |
| `device_name` | text, at most 128 UTF-16 code units, no control characters | platform name | Renaming keeps the device ID and `last_sync`. |
| `match_method` | `binary`, `filename` | `binary` | An unsupported value blocks writes. A change clears `last_sync` and keeps the account and device ID. |
| `send_metadata` | Boolean | `false` | Adds the file name, title and authors to progress uploads. During setup an absent field follows the detected server. CrossPoint selects it by default. An explicit choice takes precedence. |
| `manual_smart_sync` | Boolean | `false` | With `automatic` off, a manual sync keeps the furthest position and asks if the order is unknown. Missing or invalid values select Fully manual. |
| `manual_explanation` | Boolean | `true` | Set to false after the user confirms the toolbar explanation. |
| `sync_interval_minutes` | `0`, `1`, `5`, `15`, `30`, `60`, `-1` | `15` | How often an open book syncs a changed position. `0` is every page. `-1` is never. |
| `wake_wifi` | Boolean | `false` | Lets periodic syncs turn on Wi-Fi. |
| `sync_on_open`, `sync_on_sleep_wake`, `sync_on_close` | Boolean | `true` | Turn each sync moment on or off. |
| `auto_apply_forward` | Boolean | `false` | Applies a later reading position during automatic sync. |
| `always_show_sync_button` | Boolean | `false` | Shows the toolbar Sync button for eligible books in Automatic mode. |

- Invalid values for every field except `match_method` use the default and do not block writes.
- Accounts saved before `sync_interval_minutes` existed sync every 15 minutes while reading. Before, they synced on every page.

### Last sync time

- `last_sync` is the last successful progress exchange for this account on this device. Failed and cancelled exchanges do not change it.
- Changing the server, username or `match_method` clears it.
- A successful exchange updates it in memory. Sleep, closing the book (also for USB and power-off) and account or settings edits save it.
- Sleep writes nothing if no exchange succeeded since the last write. A sync that ends while the device sleeps queues its own write and does not wait.
- A crash can lose the time. It is informational only.
- A delayed write keeps newer account settings and never brings back a removed or changed account.

## Android preferences

Android keeps these in private SharedPreferences. They change no book, settings or database version. Android removes them when the app is uninstalled.

- Individual imports use a content hash in `books/`. Reopening the same book reuses its private path across `.epub` and `.epub3` names or across `.md` and `.markdown` names. This keeps progress and annotations. Folder books use a URI hash in `library-cache/`. New copies retain the lower-case file extension so the reader can select the right format. Opening a folder book replaces the previous cached copy.
- `book-filenames` keeps the source file name of imported and cached books. KOSync `filename` matching uses it instead of the internal hashed name. Books imported before this existed must be imported again. A missing name turns off filename matching for that book only.
- `screen-brightness` holds an integer `level` from 0 to 100. Missing, invalid or negative values follow the system. Completed gestures, slider changes and Follow system are written on a separate worker. Cancelled gestures are not saved. It controls normal Android brightness, not the BOOX frontlight.
- `screen-warmth` holds an integer `level` from 0 to 100 for the Android reader tint. Missing or invalid values use 0. Completed gestures and slider changes save on the same worker as brightness.

### Android resource folders

- `user-folders` SharedPreferences hold the chosen document-tree URIs under `dictionaries`, `fonts` and `custom-pins`, each with a `-label` key for its display name. A missing key means no folder.
- Read access persists through Android's document provider. Clearing a resource folder never removes a Library folder's access.
- `user-folders/` in app data holds disposable working copies, one folder per kind, apart from downloaded dictionaries and saved data.
- A worker scan records provider identity, relative names, sizes and dates in `.inventory`. A changed snapshot replaces the folder through `-pending` and `-previous` siblings.
- A failed read keeps the previous snapshot. An interrupted swap is recovered at the next refresh when the active folder is missing.
- Dictionary offset indexes and `.ifo.kobalt-ready` markers exist only in these copies. Dictionary IDs are `folder:` and the relative base name.
- Changing a folder keeps saved choices. Choices that are no longer available use the normal automatic fallback.

### Android deferred KOSync

- WorkManager keeps a small pause snapshot in its private database: the document digest, local position and percentage, optional metadata, the device name, the last remote position and time seen, the last uploaded position, and the account identity and policy.
- If the snapshot is too large, Android omits the optional filename, title and authors together. It rejects the job if the remaining progress and comparison data still exceed the limit.
- The snapshot holds a SHA-256 of the account key, never the key itself.
- The worker reads the private `kosync.json` and stops when the credentials or policy changed. A changed `last_sync` alone is allowed.
- Returning to the app cancels pending work through a generation number in private SharedPreferences.
- A successful deferred sync stores a time and the acknowledged position in private preferences, per account and document.
- Each new pause copies that acknowledged position into its job. A retry never uses a later acknowledged position to overwrite newer server progress.
