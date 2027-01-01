# Settings

The reader saves global preferences in `reader-settings.json` by default. On packaged Kobo builds it uses `.adds/kobalt/userdata/settings.json`. Both use schema 1.

- The file is at most 128 KiB. Builds up to 1.0 beta 12 treat a file over 16 KiB as damaged and move it to `backups/`. Kobalt writes compact JSON when the indented form is over 16 KiB, but a full list of 48 presets can still pass that size.
- Settings without a `schema` are older settings. Kobalt upgrades them atomically.
- Recognized retired keys are converted or removed. Invalid known values use their defaults. Unknown keys are kept.
- A file with a newer schema blocks writes until profile preparation moves it aside. See [Unusable saved data](database.md#unusable-saved-data).
- The Library's `dismissed_recent` array holds source keys removed from Recent books, including missing local files. Opening a book again or removing it from the Library clears its key. This list does not change the stored opening time or reading progress.
- For books from the device catalogue, `dismissed_native_openings` maps each dismissed key to its last reading time in milliseconds as a decimal string. A scan clears the dismissal when the device reports a newer opening. Older settings have no recorded times and keep their existing dismissals.
- The Kobalt Library saves its `library` object in `reader-settings.json` in the profile directory. On Kobo this is `.adds/kobalt/userdata/reader-settings.json`, separate from the reader settings. On hosts that use the default file, the reader and Library share it.
- The profile writer applies only changed fields. Removing a setting removes its field.
- Independent settings and unknown keys survive edits, also inside the `library` object. That object holds the Library view, sort and filter preferences.
- Kobo keeps `.adds/kobalt/config.json` outside the profile. `enabled` holds Open books automatically in Kobalt. `standalone_mode` holds Show Kobalt Library. It defaults to off. Kobalt updates the tab after it saves the setting. Each setting preserves the other. Existing installations retain both saved choices.

Every key below is optional and keeps settings schema 1. Missing or invalid values use the default. Older builds ignore keys they do not know, unless a row says otherwise.

On PocketBook, `pocketbook_standalone_mode` holds Show Kobalt Library. This Boolean defaults to off. It controls whether the Applications tile opens Kobalt's Library. The firmware's EPUB associations are independent. PocketBook creates an empty `profile/.launcher-started` marker on first use, including a direct book opening. This keeps System Integration from appearing again after dismissal. Existing settings directories, diagnostics, reader build markers and association records also suppress the offer on upgrade.

Kobo and Android store the selected update channel in `update_channel`. Values are `stable`, `beta` and `nightly`. Missing or invalid values use Stable on release candidates and final builds and Beta on other builds. Before v1.0-RC.1, a stored Stable choice uses Beta without changing the saved value. `automatic_update_checks` is `true` when Daily is chosen. A missing value means off. `last_automatic_update_check` holds the local date of the last automatic check, so Kobalt checks at most once a day.

## Display, theme and orientation

| Key | Values | Default | Notes |
| --- | --- | --- | --- |
| `ui_theme` | `classic`, `custom`; also reads legacy `playful` and `notebook` | see notes | `classic` uses the default visual style. `custom` uses the saved visual style. Legacy Playful and Notebook presets retain their appearance. Editing their visual style selects Custom. Missing keys retain the prototype fallbacks. |
| `ui_icon_style` | `plain`, `tiles`, `rings`, `soft_disc`, `keyline`, `inset_badge` | `plain` | The older `pastel` style selects tiles. |
| `ui_icon_color` | `default`, `monochrome`, `color`, `nickel_red`, `nickel_blue` | `monochrome` | A missing color uses a previous combined color selection when present. Old colored icons, tiles and rings use Color Variety. |
| `ui_palette` | `grayscale`, `blue`, `sage`, `sepia` | `grayscale` | Applies where the host offers color themes. |
| `system_grayscale` | Boolean | `false` | Show Kobalt and Nickel in grayscale on supported color Kobo readers. Other devices preserve the value. |
| `system_grayscale_confirmed` | Boolean | `false` | Both menus remember the first confirmed activation. Turning grayscale off preserves the confirmation. |
| `dark_mode` | Boolean | `false` | Dark theme for the reader and its pages. |
| `reading_timeout_minutes` | `0`, `2`, `5`, `15`, `30` | `2` | Minutes to keep the Android reading page awake after input. Zero uses the system timeout. |
| `ui_font_face` | font name | theme font | Sans-serif interface typeface, used by the Custom theme. This is the primary font override that `ui_theme` checks. At most 512 characters, as for every font key. |
| `ui_mono_font_face` | font name | theme font | Monospace interface typeface. |
| `ui_added_weight` | `0`, `2`, `4`, `6`, `8` | `0` | Extra weight for interface text. |
| `header_footer_font_face` | font name | `NV Jost` | Header and footer typeface. Falls back to IBM Plex Mono if NV Jost is unavailable. |
| `header_footer_added_weight` | `0`, `2`, `4`, `6`, `8` | `2` | Extra weight for header and footer text. |
| `sideloaded_fonts_first` | Boolean | `false` | List sideloaded families first in all typeface pickers. |
| `hide_tab_labels` | Boolean | `false` | The tab bar shows icons only. |
| `interface_text_size` | `100` to `125` in steps of `5` | platform | Interface text size in percent. Missing uses the platform's size: 125 with Kobo Large Print or a larger system text size, otherwise 100. Applies at once: the reader builds its controls again at the new size. Older builds ignore it and use their own default. |
| `softer_dividers` | Boolean | `false` | Reduces the contrast of row separators in menus and panels. |
| `screen_refresh` | `smart`, `1`, `chapter`, `6`, `10`, `20`, `manual` | `smart` | When a page turn flashes the screen. Smart flashes at a chapter start after at least 10 turns. Numbers flash every that many turns. Manually skips scheduled cleanup on page turns. Closing the menu with a tap on the page requests cleanup. |
| `page_turn_refresh_strength` | `standard`, `strong` | `standard` | On supported i.MX and MediaTek Kobos, Strong uses full mode for the reading update or for each band of a sweep. On supported BOOX devices, it requests GC for the changed reading area. It keeps the selected whole-screen cleanup frequency. |
| `show_opening_cover` | Boolean | `true` | False shows the Kobalt logo while a book opens or reopens, also at native-reader handoff. Progress and status messages stay visible. |
| `page_animations` | Boolean | `false` | Page turn animations on hosts that use the display's own animation. The saved value is the same in both themes. On the older i.MX display backend, dark mode turns animation off at runtime without saving a different value. |
| `page_turn_animation` | `off`, `sweep` | `off` | Page turn animations on Android devices other than ONYX, which draw the animation in software. The earlier values `curl` and `fade` read as `sweep`. |
| `zen_mode` | Boolean | `false` | Zen Mode: a simpler reading menu. |
| `zen_stats` | Boolean | `false` | Zen Mode shows its reading stats panel. |
| `edge_light_gestures` | Boolean | `true` | Swipes along the left edge change brightness and along the right edge change warmth. |
| `show_light_gesture_feedback` | Boolean | `true` | False hides the brightness and warmth popup and its cleanup refresh. `edge_light_gestures` still turns the gestures on or off. |
| `disable_warmth_swipes` | Boolean | `false` | True disables right-edge warmth swipes. |
| `brightness_swipe_lowest`, `brightness_swipe_highest` | `0` to `100` | `0`, `100` | Minimum and maximum brightness, in percent, that one left-edge swipe reaches. A swipe starting at or past a limit can go beyond it. The lower limit stays at least 1 below the upper limit, and out-of-range values are clamped. Settings writes only values that differ from the defaults. |
| `warmth_swipe_lowest`, `warmth_swipe_highest` | `0` to `100` | `0`, `100` | Same limits for right-edge warmth swipes, as a percentage of the warmth range. |
| `orientation` | `1`, `2`, `4`, `8` | host default | The saved reading orientation. |
| `auto_rotate` | Boolean | `false` | Follow the orientation sensor. |
| `locked_orientation` | `0`, `1`, `2`, `4`, `8` | `0` | Zero leaves rotation unlocked. Other values lock that orientation. `orientation` and `auto_rotate` choose the mode that resumes after unlocking. Older builds use their own rotation behavior. |
| `disable_reader_standby` | Boolean | `false` | True stops automatic standby on supported Kobo hosts while the reader is visible and active. Explicit sleep, closing, USB export and shutdown still work as usual. Other hosts keep the value but do not apply it. |

## Typography, layout and book normalization

These keys are global. When a book opens, they replace stale values in its book snapshot. They are not part of text inheritance or text presets.

The text values of a book (`font_face`, `font_pixels`, `line_spacing`, `text_alignment`, `weight_steps`, `font_weight`, `font_optical_size`, `hyphenation`) live in its book state. `last_text_layout` keeps the last values used, for `new_book_text: "last"`, with `line_spacing_version` and the `reading_ppi` they were saved at. Sizes are converted when the density differs.

| Key | Values | Default | Notes |
| --- | --- | --- | --- |
| `smart_justification` | Boolean | `false` | Enable Smart for justified paragraphs only while debug mode is on. Otherwise the reader uses Basic. Switching modes repaginates books while retaining parsed text. |
| `fine_typography` | Boolean | `false` | The Text panel offers quarter-point text sizes and line spacing below 100%. Changes only the controls. Saved sizes and spacing are valid with either value. |
| `default_font_face` | font name | `Libron` | The reading font for books without their own choice. |
| `serif_font_face`, `sans_font_face`, `monospace_font_face` | font name | empty | Fallbacks for the generic CSS families. Empty keeps the bundled default. |
| `page_margins` | object | none | Nonnegative values in 300 ppi pixels. Kobalt caps `margin_pixels`, `top_margin_pixels` and `bottom_margin_pixels` at one quarter of the shorter screen edge, rounded down to a multiple of 3 units. A temporary reduction to fit text on a short page leaves these values unchanged. Older builds cap all three at 120. |
| `word_spacing` | integer `80`–`120` | `100` | Space width as a percentage of the font's normal space. |
| `justification_tracking` | `0`, `5`, `15` | `0` | Extra letter spacing allowed in justified text: Normal, Subtle or More. |
| `widows_orphans` | `publisher`, `avoid`, `allow` | `publisher` | Whether single paragraph lines may sit at a page edge. |
| `bold_reading` | `off`, `bold` | `off` | Bold Mode. The retired `bionic_reading` key is copied here when `bold_reading` is missing. |
| `hide_nonlinear_fragments` | Boolean | `false` | Page turns skip non-linear sections. Links, Chapters and page numbers can still open them. |
| `two_columns_landscape` | Boolean | `false` | Two columns in landscape. |
| `chapter_starts_spread` | Boolean | `false` | A chapter that starts on a new page starts in the first column. |
| `column_spacing_percent` | `100` to `300` | `150` | Gap between the two columns. |
| `hanging_punctuation` | Boolean | `false` | Punctuation and line-end hyphens can extend into the margins and the gap between columns. Part of appearance and preview identity. |
| `ruled_lines` | `off`, `solid`, `dotted` | `off` | Draw a line below each line of text. This and the next three settings are part of appearance and preview identity. They change pixels only, so a change keeps the layout and the document cache. |
| `ruled_lines_shade` | `lightest`, `light`, `medium`, `dark`, `black` | `medium` | The gray of ruled lines. |
| `ruled_lines_width` | `text`, `column`, `page` | `column` | Ruled lines run below the words, between the margins or to the page edges. |
| `ruled_lines_offset` | `0` to `3` | `0` | Move ruled lines this many points down from the text. In vertical text they move left. |
| `inpage_footnotes` | Boolean | `false` | Turns on CREngine page notes for explicit EPUB note markup. While off, CREngine does not collect footnote links and ignores `-cr-hint: footnote-inpage` in any stylesheet, so table rows and inline boxes taller than a page can break between lines. Part of appearance identity, reflow and preview snapshots. A change repaginates. Parsed text stays reusable. |
| `vertical_justification` | `off`, `expand`, `center` | `off` | The Boolean of early development builds maps to `expand` or `off`. Needs parser format 6 or later. |
| `vertical_spacing_scope` | `all`, `protection` | `all` | Used with `vertical_justification`. |
| `paragraph_spacing` | `-1`, or `0` to `200` | `-1` | `-1` keeps the publisher spacing. Other values set the gap as a percentage of the text size. Needs parser format 7 or later. |
| `paragraph_indent` | `-1`, or `0` to `300` | `-1` | `-1` keeps the publisher indent. Other values set the first-line indent as a percentage of the text size. `0` removes it. Uses the same paragraph markers as `paragraph_spacing`. |
| `paragraph_indent_skip_opening` | Boolean | `true` | Skip positive custom indents at recognized chapter, section and scene starts. |
| `beautifier_initials`, `beautifier_spacing`, `beautifier_indent` | Boolean | `false` | Part of appearance and preview identity. Cached books keep their earlier initial markers until their cache is rebuilt. |
| `normalize_page_margins`, `reduce_chapter_spacing` | Boolean | `true` | These replaced `avoid_wasteful_styling`. Migration copies its value to each missing rule. |
| `normalize_wrapper_margins` | Boolean | `false` | Clears the side margins and padding of a `div`, `section`, `article` or `main` block that is the only element in the body. Works only with `normalize_page_margins`. Off in Recommended, on in Full. Part of appearance and layout identity. |
| `normalize_text_colors` | Boolean | `false` | Sets publisher text to black in light mode and white in dark mode, and clears publisher backgrounds. Part of appearance and preview identity. |
| `normalize_light_weights` | Boolean | `false` | Uses regular weight for light text in all reading fonts. Part of appearance and layout identity. |
| `normalize_blank_pages` | Boolean | `false` | Leaves out pages that would show only a margin or padding. Part of appearance and layout identity. |
| `normalize_body_font_size` | Boolean | `true` | Scales the book so that its body text has the reading size. Part of appearance and layout identity. |
| `book_normalization_preset` | `recommended`, `full`, `custom` | matching preset | Recommended turns on body text size and the two spacing rules. Full turns on every rule. A missing value selects the preset that matches the saved rules, or Custom. An explicit Custom stays Custom. |
| `text_presets` | array, at most 48 | 4 bundled examples | See [Text presets](#text-presets). |
| `new_book_text` | `book`, `last` or a preset `id` | follows `inherit_text_layout` | Kobalt keeps writing `inherit_text_layout` for older builds. |
| `text_presets_open` | Boolean | `false` | Whether the Text panel shows the preset cards. |

### Text presets

- Each entry stores `id`, `name`, `font_face`, `half_points`, `line_spacing`, `text_alignment`, `hyphenation`, `weight_steps`, `font_weight` and `font_optical_size`. Bundled examples also store `example`.
- Presets keep whole variable weights from 1 to 1000 and whole optical sizes from 1 to 32767. An optical size of 0 selects the font default. The reader limits both values to the selected font’s range when applying a preset.
- Sizes are in points, so a preset looks the same at every screen density. `half_points` counts half points. The optional Boolean `extra_quarter_point` adds a quarter point: 8.75 pt is `half_points: 17` with `extra_quarter_point: true`. Kobalt writes it only when it is true. It has no effect at 48 pt.
- `line_spacing` is a whole percentage from 80 to 300. An invalid value uses 150.
- Builds up to 1.0 beta 12 ignore `extra_quarter_point`, so 8.75 pt loads as 8.5 pt. They replace a `line_spacing` below 100 with 150. They write these values back when they save settings. A book with a line spacing below 100 opens at 100% in those builds.
- A preset never stores margins or Styling values.
- The array order is the order in the Text panel. New custom presets go first. Loading puts custom presets before examples and keeps the order in each group. Use, rename and update do not change the order.
- Builds up to 1.0 beta 12 keep only the first eight presets and drop the rest when they save settings.
- A missing array means the built-in examples. An empty array means the user deleted all presets.
- `id` is at most 64 characters and `name` at most 24. `font_face` is at most 512 characters, and empty means Publisher fonts. `half_points` is 12 to 96.
- Reading settings writes the cleaned list back to disk when it changes. Cleanup drops entries that break these rules, duplicate IDs and entries after the 48th. Invalid optional values use their defaults. A preset keeps its font name even when that font is unavailable.
- Books keep their own text values. Changing or deleting a preset never changes a book. The book-state field `text_preset` records the preset last applied; see [Book state](book-state.md).

## Headers, footers and progress

| Key | Values | Default | Notes |
| --- | --- | --- | --- |
| `header_footer` | `default`, `alternative_a`, `alternative_b`, `phone`, `custom` | see notes | With no saved header or footer settings, PocketBook uses Kobalt at every screen size. Other devices use Phone when the short edge is under 3.4 inches and Kobalt otherwise. Phone hides the header and keeps the usual footer. Explicit choices survive device detection and rotation. Older builds do not know `phone` and can fall back to their default preset. |
| `header_footer_custom` | object | none | The Custom layout: the six slots (`top_left` to `bottom_right`), `progress_bar`, the optional `progress_bar_position` (`bottom` or `top`; missing or unknown means `bottom`, which is what older builds draw), the optional `progress_bar_ticks` (missing means no chapter ticks, as in older builds), `uppercase`, and the header and footer sizes. Used when `header_footer` is `custom`. |
| Custom slot options | `align_to_margin`, `greyscale` | off | Each key stores an array of booleans in slot order. Margin alignment applies only to left and right slots. Older builds ignore these keys and may drop them when saving the Custom layout. |
| `header_footer_text` | object | Medium, or the stored Custom size | Holds `header_size`, `footer_size`, `header_font_size` and `footer_font_size` apart from the preset. The first preset or size edit saves the current sizes. Preset changes then keep them, and size changes do not overwrite Custom. |
| `strip_padding` | 0 to 48 (300 PPI pixels) | 0 | Extra height shared by both strips in Custom layouts and `header_footer_text`. Independent of the font size. Older builds may drop these optional fields when saving. |
| `header_font_size`, `footer_font_size` | `24` to `48` (300 PPI pixels) | legacy size | Stored in Custom layouts and in `header_footer_text`. A missing value uses the legacy Small, Medium or Large size (24, 26 or 28). Off hides the strip and keeps its size. Saving also writes the legacy size string, or Off. Older builds may drop the numeric fields when they save. |
| Custom slot values | includes `page_turn_time`, `chapter_load_time`, `battery_percent_only`, `book_pages_left` | | `battery_percent_only` shows the percentage without the icon. `battery_percent` keeps the icon. An older build shows an unknown slot as Nothing and keeps the rest of the layout. It saves `nothing` for that slot only when the user edits the Custom layout in that build. |
| `header_footer_percentage_format` | `whole`, `decimal` | `whole` | Decimal shows one decimal place in the header, the footer and their previews. Both count the current page and round down. |
| `time_remaining_format` | `detailed`, `approximate` | `detailed` | Display only. Applies to the header, the footer and Kobalt sleep screens. Does not change the stored pace or cache identity. |
| `secondary_page_numbers` | `roman`, `arabic`, `letters`, `prefixed`, `upper_roman` | `upper_roman` | Front matter and back matter each count from the start. |
| `stats_word_scope` | `main`, `volume` | `main` | Main uses the main-text boundaries for the Book figures in Stats. Volume uses the full publication. The lock screen follows this choice. The Android and desktop libraries show main-text progress from the book’s `percent` field in either mode. |
| `activity_welcome_seen` | Boolean | `false` | Activity showed its first-opening alert. |
| `dense_stats_chart` | Boolean | `false` | Written through the profile writer. If the write fails, the graph goes back to the saved mode. |

## Controls, navigation and dictionaries

| Key | Values | Default | Notes |
| --- | --- | --- | --- |
| `page_navigation` | `taps_and_swipes`, `taps_only`, `swipes_only`, `buttons_only` | `taps_and_swipes` | How pages turn. `buttons_only` needs page buttons; without them the saved value acts as the default. One-handed tap zones turn Taps only and Buttons only into Taps and swipes. |
| `long_press_duration_ms` | `500`, `750`, `1000`, `1500` | `500` | Time to recognize a long press on the reading page, in milliseconds. |
| `tap_zones` | `left_right`, `reversed`, `top_bottom`, `one_handed` | `left_right` | Where taps turn pages and where taps open the menu by default. |
| `menu_gesture` | `tap`, `swipe_up`, `swipe_down`, `tap_or_swipe` | `tap` | How to open the reader menu from the reading page. If this key is missing, the retired `swipe_up_for_menu` Boolean migrates to `swipe_up` when true or `tap` when false. |
| `default_menu_view` | `minimal`, `none`, `seek`, `stats` | `minimal` | View shown when the reading menu opens. `none` selects Standard, the former Default style. Older profiles map enabled `pin_stats` to `stats` and enabled `show_navigation_thumbnails` to `seek`. |
| `annotation_interaction` | `toggle`, `quick` | `toggle` | Toggle: holding text starts a highlight in Annotate mode and looks it up outside that mode. Quick: holding text starts a highlight, and the Annotate button is hidden. |
| `menu_reading_time` | `session`, `today`, `off` | `session` | Selects the reading menu’s time counter. Off hides only the message. |
| `ignore_inactive_reading_time` | Boolean | `true` | Pauses Kobalt reading time in the reading menu and Settings. |
| `never_ask_to_finish` | Boolean | `false` | Skips the finish question for all books. Does not change the per-book `suppress_finish_prompt` choice. |
| `immediately_save_highlight` | Boolean | `false` | Saves a new highlight on release in Toggleable or Quick annotation mode. |
| `more_footnotes` | Boolean | `false` | Footnote detection uses Standard when false. Include more links previews eligible inline links in either direction when true. |
| `minimal_annotation_mode` | Boolean | `false` | Hides the annotation bar. |
| `marks_sort` | `position`, `newest`, `oldest` | `position` | Shared sort order of the Bookmarks, Annotations and My Words lists. |
| `button_actions` | object: control ID to `previous`, `next` or `none` | native direction | `page_upper` and `page_lower` name the page buttons by their position as the device is held, so turning the device upside down swaps them. The optional boolean `invert_landscape` swaps page buttons in landscape while reading and defaults to false. Volume IDs name physical buttons. Unknown IDs and values stay when a known button is edited, so a profile can move between devices. |
| `reverse_page_swipes` | Boolean | `false` | Reverses horizontal page-turn swipes against the page progression. Independent of navigation mode and tap zones. |
| `tappable_links` | `off`, `footnotes`, `all` | `footnotes` | `off` is shown as Always require long press. |
| `chapter_groups` | `current`, `all`, `off` | `current` | Whether chapter groups can collapse and which open expanded. Does not change layout, chapter statistics or positions. |
| `reading_cards_expanded` | Boolean | `false` | Last size used for dictionary lookups and footnotes. False uses an anchored card on supported screens when it fits. True uses the full-width panel. Phones and smaller devices use the full-width panel without changing this value. |
| `dictionary_font_face` | font name | empty | Dictionary and footnote panel font. Empty follows the open book's body font, including its fallback. |
| `dictionary_font_size` | `80`, `100`, `120`, `140` | `100` | Percent. Applies to definition and footnote panel text. |
| `dictionary_alignment` | `default`, `left`, `center`, `right` | `default` | Default follows the source formatting. Applies to dictionary and saved-word definitions and footnote panel text. |
| `web_search_provider` | `duckduckgo`, `google` | `duckduckgo` | Provider for Search the Web in dictionary lookups. DuckDuckGo opens Lite. |
| `save_looked_up_words` | Boolean | `true` | Invalid values are removed. See [Saved words](annotations.md#saved-words). |
| `session_timeout_minutes` | `15`, `60`, `240`, `360`, `720`, `0` | `15` | New session after sleep. `0` is Never. See [Reading sessions](database.md#reading-sessions). |

## Sleep screens

- The default sleep screen is the book cover with Bookmark.
- A one-time cleanup changes `sleep_screen: "stock"` to `"cover"` and sets `sleep_defaults_migrated`. A later explicit choice of Kobo's screen then stays.
- The removed `band` style falls back to Bookmark. Explicit `card` and `none` stay. `overlay` reads the user's PNG files, which are not saved data.
- `sleep_design` selects the design: `stock`, `custom`, `page`, `bookmark`, `card`, `cover`, `seal`, `medallion`, `pill`, `caption`, `widgets`, `night`, `ring`, `framed`, `lines`, `letter` or `overlay`.
- A missing or invalid `sleep_design` uses the legacy `sleep_screen` and `sleep_tile` pair. Choosing a design also writes that pair for older builds. When a later change to the pair no longer matches `sleep_design`, the pair wins.
- Older builds show new designs as the cover with Bookmark. Page and Overlay keep the saved indicator.
- `sleep_greeting` is the Night greeting, at most 40 UTF-16 code units. Missing, invalid or empty text uses Goodnight.
- `sleep_custom` holds the Custom design. `same` is a Boolean, default true. `sleep` and `off` each hold:
  - `background`: `cover`, `page`, `overlay`, `wallpaper` or `plain`. Default `cover`.
  - `status`: `none`, `random`, `bookmark`, `card`, `seal`, `medallion`, `pill` or `caption`. Default `bookmark`.
  - `wallpaper`: an optional file name in `.adds/kobalt/wallpapers`. Empty means a random wallpaper. A name with a path separator, or longer than 255 characters, is ignored.
- Each invalid `sleep_custom` field uses its own default. A `sleep_custom` value that is not an object is removed.
- With Custom selected, the legacy pair stays `cover` and `bookmark`. Older builds that support Custom show an unknown status as Bookmark.
- `random` is chosen per layer and per session. A saved snapshot records the status it shows.
- `sleep_positions` maps a status (`bookmark`, `card`, `seal`, `medallion`, `pill`, `caption`) to `left`, `right`, `top`, `bottom`, `top-left`, `top-right`, `bottom-left` or `bottom-right`. Missing and invalid entries use the status's own place. A book can override this map in its book state.
- `sleep_follow_orientation` is a Boolean, default true. True keeps the reading orientation on sleep and power-off screens. False uses portrait, or inverted portrait when reading that way. Kobo controls its own Stock screen.

## Feature toggles

- `disable_recent_books`, `disable_navigate`, `disable_stats`, `disable_annotations`, `disable_bookmarks`, `disable_kosync`, `disable_words`, `disable_highlight_links`, `disable_activity` and `disable_menu_book_progress` are Booleans, default false. They hide parts of the interface.
- `disable_recent_books` hides the reading menu button and skips background preparation of the list. It does not erase reading history.
- `disable_kosync` also stops KOSync activity. `disable_words` also stops saving looked-up words.
- `disable_highlight_links` hides manual link discovery. It does not change `tappable_links`, long-press Follow link or saved annotations.
- Hiding Stats also hides Activity. The Activity value itself does not change.
- Hiding a part resets the settings that depend on it:
  - Navigate or Stats as the default menu view resets to Minimal.
  - Hiding Stats resets Compact chapter graphs.
  - Hiding Annotations resets Minimal annotation mode.
  - Hiding Bookmarks, Annotations and My Words together resets their shared sort order.
  - Hiding My Words resets `save_looked_up_words`.
- Saved reading data, reading history, time estimates and sync credentials stay.

## Rendering, debugging and power

- `rendering_mode` is `hybrid`, `fast` or `accurate`. Default Hybrid.
  - Settings offers Hybrid and More accurate, and Fast only in debug mode. Without debug mode, a saved `fast` stays saved and opens as Hybrid.
  - A changed mode reopens the book on the engine worker with fresh source and resource caches. The position and session stay. That opening skips the parsed-book cache but does not delete it.
  - Older builds ignore the key and keep it.
- `hybrid_pagination` sets [Hybrid engine pagination](../reader/settings.md) after text or layout changes. It accepts `default` (the default), `battery_efficient` or `quick`.
- `debug_mode` is a Boolean, default false. System > Developer > Debug mode sets it. It shows the Debug tab and lets `rendering_mode` select Fast.
- `turn_off_wifi_on_open` is a Boolean. Smart Wi-Fi power saving defaults to true on supported Kobo firmware 4 devices. Other hosts leave a saved choice alone. Earlier builds that removed this key cannot preserve an opt-out.

## Retired keys

| Key | Handling |
| --- | --- |
| `native_hide_status_bar` | Removed during normalization. The Mac screen preset controls the status bar. |
| `light_dark_mode_shortcut` | Removed during normalization. Light always shows Dark mode on hosts with a frontlight. Dark mode stays in Settings on every host. |
| `book_beautifier` | Removed during normalization. False turns every `beautifier_*` rule off. True keeps the selected rules, and missing rules become true. |
| `avoid_wasteful_styling` | Copied to `normalize_page_margins` and `reduce_chapter_spacing`, then removed. |
| `show_link_indicator` | Ignored. A saved value stays in the file. |
| `playful_theme`, `ui_colorful_icons` | Prototype keys. Read to choose `ui_theme` and `ui_icon_style` when those are missing. |
| `bionic_reading` | Copied to `bold_reading` when that is missing, then removed. |
| `slightly_larger_text` | Converted when a reader opens, where the platform's size is known. True becomes `interface_text_size` 115 when that is missing and the platform uses the standard size. Under a larger platform size it chooses no size. Then removed. |
| `show_header`, `show_footer`, `show_clock`, `show_progress_bar`, `header_text_size`, `footer_text_size` | Converted to a `header_footer` preset, or a Custom layout, when `header_footer` is missing. An explicit Small size with the default layout is saved in `header_footer_text`. Then removed. |
| `last_header_footer` | Copied to `header_footer` when that is missing, then removed. |
| `pin_stats`, `show_navigation_thumbnails` | Read to choose `default_menu_view` when that is missing, then removed. |
| `inherit_header_footer`, `show_navigation_bar`, `navigation_bar_buttons`, `columns`, `column_spacing`, `smooth_images`, `heavier_interface_text`, `kobalt_sleep_screen`, `highlight_help_seen` | Removed during normalization. |
