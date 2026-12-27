# UI copy guide

All user-facing text in Kobalt lives in `assets/en.strings`. Write it like a calm, plainspoken person explaining how a book reader works, not like a technical specification, a marketing page or a commit summary.

## Voice and tone

- Address the reader directly ("your book", "your reading progress") and use natural contractions (`won't`, `doesn't`, `couldn't`, `you're`) in descriptions, notices and dialogs.
- Keep labels short (one to four words) and descriptions concise (one or two sentences) so they read cleanly on small e-ink screens without wrapping into dense blocks.
- State what the control does or what the reader needs to know. Cut filler, praise or vague mood copy such as "The familiar choice for web search", "A special mode for those who want to focus" or "Your reading hours start here".
- Match the phrasing of neighboring strings on the same screen before inventing new wording.

## Patterns to avoid

Agents tend to fall into a few recognizable habits when writing UI copy. Catch and rewrite these before saving `assets/en.strings`:

| Habit | Avoid | Write instead |
| --- | --- | --- |
| Clipped reassurance ending in `stay`, `continue`, `return` or `are kept` | `Hides the Activity section in Stats. Reading history continues.` | `Hides the Activity section in Stats. Kobalt will still track your reading history.` |
| Bare `stays` or `is kept` after an action | `Remove cached files, then close the book. Reading data stays.` | `Clears cached book layouts, then closes the current book. Your reading data won't be deleted.` |
| Stage-direction present tense for future actions | `The book closes. Your device restarts to apply this.` | `This will close the book. Your device will restart to apply this.` |
| Staccato stacks of tiny disconnected sentences | `Applies to all books. Uncheck all rules to turn off. Book files are never changed.` | `Applies to all books without modifying the original EPUB files. Uncheck every rule to turn normalization off.` |
| Trailing one-word fragments | `Preview the previous or next chapter. Default.` | `Preview the previous or next chapter (default).` |
| AI filler and stiff phrasing | `This ensures your chosen margins are applied.` / `Applies at once.` | `Ignores the publisher's page margins so your Kobalt margin settings are used instead.` / `Takes effect immediately.` |
| Redundant or awkward wording | `Your current ongoing streak is at 5 days.` / `Items created longest ago come first.` | `Your current streak is 5 days and counting.` / `Oldest items first.` |
| Rubber-stamped error suffixes | Repeating `Your reading position was kept.` on every error | Only mention saved data when the user might expect loss, and phrase it naturally (`your reading position hasn't changed`). |
| Unsolicited lectures in error messages | `Check the server certificate. Keep certificate verification enabled.` | `Check the server's SSL certificate, hostname and your device's date and time.` |

## Clarity and vocabulary

- Match the toggle description to its label. An imperative label can take an imperative description. Make exceptions explicit. Under `Reduce chapter-start spacing`, write `Still leave space above chapter-opening illustrations.`
- Use the reader's vocabulary instead of internal, protocol or DOM terms. Avoid `initial font override`, `automatic fallbacks`, `cleanup refresh`, `path prefix`, `x-auth authentication`, `pagination gaps`, `folder entries` or `a block that holds a whole chapter`.
- Say `text formatting` or `text settings` rather than `text` when referring to font, size or spacing. `Books keep their text.` sounds like it refers to the words in the book.
- Verify the exact current label and behavior before naming another setting or option in copy. Never leak an internal config value such as `None` when the interface calls it `Standard` or `Minimal`.
- Keep error messages focused on what failed and what the reader can check or do next.

## Punctuation and formatting in `assets/en.strings`

- Use straight apostrophes (`'`) in new and edited strings.
- Use a single typographic ellipsis (`…`), not three dots (`...`), for in-progress states (`Syncing…`, `Loading…`) and actions that open a further step (`Save as new…`, `Export as Markdown…`).
- Avoid em dashes and semicolons in short UI strings. Use a comma or two clean sentences instead.
- Use sentence case for setting labels, descriptions, notices and option text. Match existing title-case conventions only where the surrounding screen already uses them (such as modal dialog titles).
- Keep `/* Arguments: ... */` comments accurate whenever a string takes `%1`, `%2` or other placeholders, and preserve every placeholder when editing an existing string. The [string generator](building.md#assets) checks literal keys, including calls split across lines. Check placeholders against the caller, including arguments supplied after the lookup.

## Agent workflow

- Read this guide before adding or editing any string in `assets/en.strings`.
- Inspect neighboring strings in the same section of `assets/en.strings` to keep tone, terminology and length consistent.
- List every new or changed user-facing string in your final summary so the user can review the wording before release.
