# Book state

Each book has one record in `kobalt.sqlite`: `book_state(identity, format, revision, payload)`. The payload is a JSON object of at most 16 KiB. The record format is 1.

- The `book` and `fingerprint` fields identify the publication.
- Local TXT, Markdown and FictionBook records keep two independent keys at every checkpoint. `fingerprint` hashes the original basename and normalized source. `document_fingerprint` hashes the format and normalized UTF-8 source without the filename. Markdown accepts either file extension. A FictionBook uses the same content fingerprint inside or outside a ZIP archive.
- On a verified match Kobalt keeps the original `fingerprint` for annotations, saved words and history and adds `document_fingerprint` for future opens and moves. For records originally keyed by content alone, `uses_document_key` keeps those associations on the content key while Kobalt adds the basename key. EPUB and sync matching are independent of this choice. Without that field Kobalt checks the old name against the current content. If the book was renamed before its first open after upgrading, Kobalt verifies only one candidate of the same format, checking the last eight reading sessions by start time before the eight most recently added book records. It tries the first missing file or same-name copy in that order. An older move or another missing book can prevent recovery. To avoid this, open and save the book under its original name once before renaming it. Subsequent moves use the content fingerprint without this limit. A different edition gets its own fingerprint.
- The record stores the canonical reading position, book-specific text preferences, dictionary choices and native progress reconciliation fields.
- The Android and desktop libraries read main-text progress from `percent`, regardless of the scope selected for Stats.
- Global layout preferences stay in the [reader settings file](settings.md).
- Bookmarks and annotations live in their own tables, not in this record.
- A file that is opened without a record can be a moved, renamed or copied book. Kobalt then looks for records with the same `fingerprint` and copies the one that was read last, according to the reading history. Without a history, it takes the record that was added last. The copy gets the new `book` identity. If a longer path takes the copy over 16 KiB, Kobalt trims optional fields in the same order as for a checkpoint. After that, each path keeps its own record. This applies to `file://` identities only. A book that was reset has a record, so it starts at the beginning.
- Legacy JSON book state uses a host prefix, the SHA-256 of the UTF-8 book identity and `.json`. Its `schema` is 1. Profile preparation imports these files; see [Database and recovery](database.md#profile-migration-and-cleanup).

## Checkpoints

- Saves go through the background checkpoint writer.
- An unchanged checkpoint does not write its row.
- A changed checkpoint replaces only that book's object and increments `revision` in the same transaction. The revision counts changes. It is not a stale-writer check in the current checkpoint API.
- A changed checkpoint keeps extra fields of the supported record loaded at opening and replaces the fields the reader owns. It keeps the dictionary choice already in storage, even if the snapshot was taken before a later choice was saved. Changing a dictionary choice updates only its field in an existing record. Clearing the choice removes the field. A native unread reset is the exception: the reader's record replaces the stored one, so the choice comes from the reader's record.
- Display and session values are not saved: chapter titles, page counts, current and next page numbers, the resolved display font, cached-page counts, Fast source-word counts, estimated bookmark and highlight page labels, and the loaded slice start. The next save removes them from older records. Diagnostic snapshots still include them.
- Older annotations without a chapter label get a display label from their position. The record is not rewritten.

On PocketBook, the native progress field records the stock profile, book path, position and timestamp observed at opening or after the last successful publication. After the firmware commits a change, the profile writer updates the saved baseline and tells the live reader to use it for later checkpoints. A different stock position or a changed position timestamp triggers an exact passage lookup on the next open. An unchanged stock checkpoint leaves Kobalt at its saved position.

Kobalt keeps one read-only descriptor for the book while it holds the PocketBook progress snapshot. This keeps the FAT inode stable between the Home progress read and the reader opening the book. Kobalt updates the PocketBook Home row only if it matches the snapshot from opening or the last successful write. It reads the new snapshot in the same transaction and keeps it only after the commit succeeds. If the EPUB location cannot be encoded exactly, Kobalt keeps the stock position and its timestamp.

## Mark as unread and reopening

Marking a local document unread in the Library keeps its identity keys and clears progress. When only a legacy key exists, opening verifies it against the current bytes before restoring a saved passage. A different edition cannot inherit that passage.

- When Nickel marks a book as unread, Kobalt keeps the book identity and the fields listed below.
- It removes only reading progress: the position and imported native location, page and chapter fields, percentages, `finished_position`, `suppress_finish_prompt`, `nickel_progress`, `native_import_checked`, `sync_pending` and the native write-back fields.
- It keeps everything else: book-specific text preferences and `text_preset`, `dictionary_id`, `image_views`, annotations, `hide_book_on_sleep_screen`, `memory_limit_warning_dismissed`, `sleep_positions`, `main_text_marks` (with `fingerprint`), `main_text_hints` and `page_estimate`. The reopened book keeps its own settings.
- Reopening a finished book resets only the reading position and the finished status. Book-specific preferences and annotations stay.

## Optional fields

All fields keep record format 1, legacy JSON schema 1 and database schema 4. Missing or invalid values use the default.

| Field | Type | Default | Notes |
| --- | --- | --- | --- |
| `hide_book_on_sleep_screen` | Boolean | `false` | True keeps the selected sleep and power-off design and anonymous progress, but leaves out the cover, title, author, chapter name and page text. Reading-page and PNG modes use an opaque background. Kobo's native screen uses a safe Kobalt fallback. Not inherited by other books. Older builds ignore it and do not hide the book. |
| `memory_limit_warning_dismissed` | Boolean | `false` | True after the reader closes this book's memory limit notice. The top bar then no longer shows its warning button for this book. Saved only when true. Older builds ignore it. |
| `note_reference` | string | none | The referring body passage for a saved in-page note continuation. The position keeps the character in the note. Without a usable reference, the reader opens the source passage. |
| `suppress_finish_prompt` | Boolean | `false` | True suppresses this book's finish prompt only. |
| `text_preset` | string | none | ID of the text preset last applied to this book. |
| `sleep_positions` | object | global `sleep_positions` | Same format as the global setting. Wins over it for this book. |
| `main_text_hints` | object | scan the EPUB | See [Main text marks](#main-text-marks). |
| `main_text_marks` | object | publication defaults | See [Main text marks](#main-text-marks). |
| `stats_main_percent`, `stats_volume_percent` | numbers | none | Saved progress for both `stats_word_scope` values, so the private sleep screen can follow the scope without opening the book. |
| `native_import_checked` | Boolean | `false` | True when the reader recorded its native baseline without a failed import. Kobo retries a matching CFI from an older checkpoint when this field is missing and the position was never imported. |
| `native_writeback_failure` | object | none | The latest native save or mapping failure: result, failure flags, safe error codes and UTC time. No book text or positions. It stays through later successful saves and reopening. |
| `image_views` | array, at most 64 | Fit | See [Image views](#image-views). |
| `whole_body_font` | object | absent | Optional whole-book measurement for Hybrid. `key` binds it to the publication and parsing policy, including user CSS. `urem256` is the dominant size in 256ths of the root font (128–512), or zero to keep publisher sizes. A missing, invalid or mismatched entry falls back to sampling. |
| `page_estimate` | object | reference weights | See [Page estimate](#page-estimate). |

### Main text marks

- The manual `start` and `end` each store the TOC entry’s zero-based `index`, `title`, source `position` and resolved `anchor`. For an older choice without an anchor, the reader checks the index and title. It ignores the choice if the entry no longer matches. If the entry matches, the reader saves the resolved anchor or removes the choice if it cannot resolve the boundary.
- If the boundaries cross on load, the reader drops the manual end first. It drops the manual start only if the range is still invalid.
- The start points to the first included passage. The end points to the first excluded passage, or the end of the spine.
- The reader recalculates page numbers after reflow. The resume position and bookmarks keep their source locations.

Kobalt saves the publisher’s boundaries separately in `main_text_hints` with the next checkpoint. Manual marks still take precedence. The record stores the EPUB `fingerprint`, `spine_items`, source paths `start` and `end`, and their element order within each spine item (`start_order` and `end_order`, or -1 when unavailable). Two empty paths mean the scan found no boundaries. When a provider declares a [separate cache version](caches.md#compatibility-keys), only the fingerprint inside the hints includes the provider ID and version.

Books using a fallback spine resource use version 3. If a chapter fails to parse, the reader can now select a different alternative from the same EPUB. Earlier hints can point into the wrong chapter. Other books retain version 1. When a chapter window skips a chapter with alternatives, Kobalt keeps its boundary scan in memory and defers saving or restoring hints. When the selected paths are confirmed, Kobalt can save the completed scan. If opening a chapter selects another file, Kobalt scans again with the recovered path. Kobalt also scans again if the record is missing, the version differs, the fingerprint changes, the spine count differs or a text node lacks its source order. A failed resource read leaves no record. If the checkpoint would exceed 16 KiB, Kobalt drops the hints first. Older builds can ignore the field.

### Image views

- Each entry holds an image ID, `zoom` from 1 to 8, and the image center `x` and `y` from 0 to 1.
- The ID is a SHA-256 of the decoded dimensions and opaque pixels, computed on the engine worker. Reflow and repeated references keep the same ID. Changed image content gets a new ID.
- Fit removes the entry.
- The reader keeps the 64 most recently adjusted views. It drops the oldest when a checkpoint would go over 16 KiB.
- Older builds do not apply the views. Whether they keep them depends on their book-state handling.

### Page estimate

`page_estimate` keeps the estimated page numbers of chapter mode stable when the book opens again. It is derived data. Losing it only loses the stable numbers, never reading data. It is saved with the reading position and adds no write. Its `version` is 1.

- `weights`: the ten corrected weights for this book. They apply to every later opening. A missing weight, or one outside -1000 to 1000, means the reference weights are used.
- `layout`: a digest of the settings, viewport, slice size, parser format, rendering policy and registered font contents that decide the pages. The engine reuses verified SHA-256 digests for bundled fonts. For other fonts it reads each file and includes its byte count and CRC-32. This detects changes even when the family name and file timestamp stay the same, unless both the size and CRC-32 match.
- `spine_items`: the number of spine items.
- `place`: the spine item, slice start character, page in the part and pages in the part at the saved position. `page` and `item_page` are the book page and the spine-item page shown there. An invalid place is dropped.
- `read`: runs of spine items laid out as a whole: the first item, then the real page count of each. Empty items count 0. At most 500 items.
- `parts`: for items laid out in several slices, the item, its character count, then the start, end and page count of every slice. At most 2,000 slices.
- A run stops at its first invalid page. A read item keeps its saved pages until all its slices have a layout.
- `whole_book`: true when a whole-book layout saved the record, as Hybrid and More accurate do. Then `read` holds every spine item and `place` counts from the start of the spine item. The book opens in chapter mode with whole-book page numbers.
- `kept`: the estimated pages of each spine item as first shown, to two decimals, so the numbers do not move on reopening. Left out above 500 spine items, and once every item has real pages.
- `whole_spreads`: in two-column mode, the total screens of the completed whole-book layout. A chapter saves the page of its first column, so a backward turn after reopening keeps the same number. At the end of the book the number is the whole-book total.
- `chapter_ticks`: where chapters start on the progress bar, as fractions of the main text from 0 to 1, rounded to six decimals. A whole-book layout measures them, so a book that opens again in chapter mode shows them at once, where the whole book puts them. An empty list means the book has none, so it is not measured again. Optional; older builds ignore it.
- `chapter_ticks_range`: the main text marks that `chapter_ticks` were measured for. The ticks apply only for the same marks.
- `place`, `read`, `parts`, `kept`, `whole_spreads` and `chapter_ticks` apply only when `layout` and `spine_items` match.
- When a checkpoint goes over 16 KiB, Kobalt drops `main_text_hints` and `whole_body_font` first, then `read`, then the whole record, then image views.
- Older builds ignore the record. Whether they keep it depends on their book-state handling.
