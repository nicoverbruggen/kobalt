# Dictionary checks

Label `dictionary`. Build `mac-tests`, then run `ctest --preset mac -L dictionary` from the repository root. `ctest --preset mac -N -L dictionary` lists its tests.

These checks cover word lookup, dictionary editing, dictionary book search, downloaded dictionaries, the dictionary chooser and dictionary rendering. `model.dictionary-store` uses controlled network replies and needs no live download. It checks that a download writes its temporary file off the reader thread while the reader takes input. Cancellation, network errors, redirects and checksum failures must release the transfer and remove the temporary file. `component.ui`, in [Settings and controls](settings.md), checks the dictionary rows, the chooser, the editor, definition rendering and the keyboard refresh policy.

`model.saved-words` checks My Words storage: case variants of a word share one row, a repeated lookup counts and keeps its first sentence, removal, one book's list against every book's list, relocation after a move, words saved without a dictionary entry, which never replace a saved definition, Unicode and length limits, the migration from schema version 3 and rejection of a future version. The desktop checks use controlled dictionary replies to exercise My Words, dictionary switching, editing, search, and add and remove feedback. The expanded dictionary panel puts Search in book and My Words under More. Tapping the lookup word opens the editor. The standard narrow phone panel keeps Edit lookup under More. The `myWords` gallery case seeds words with fixed dates, including one from a book that is not on the device. It captures the saved and unsaved lookup, the add and remove feedback, the Words tab, the word view, every book's words and a word whose book is missing.

These checks use a controlled keyboard. They do not establish physical Kobo or Android keyboard and touch behavior.

`model.dictionary-store` also checks folder dictionaries with plain and compressed definitions, StarDict metadata, Unicode lookup, index invalidation and selection alongside other dictionaries. Kindle smoke tests use a nested StarDict folder in the isolated profile. No external dictionary is required.

The download fixture fires the active network reply’s inactivity timer to check the failure state without waiting for the real timeout. Stopping a transfer from Settings clears progress without marking the row as failed. For an optional end-to-end check, pass a local catalogue ZIP named after its ID as the only argument to `kobalt-dictionary-store-tests`. Use `pl-pl.zip` to check Polish capitalization and inflections. The controlled reply streams the file through the download worker. The ZIP must match the catalogue size and checksum.

The dictionary store test switches to string-key mode to check the cancellation status and the error for a damaged installed dictionary.
