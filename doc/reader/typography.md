# Text and typography

New books start with the text style of the last book read.

- Settings > Defaults > Text for new books can choose the book defaults or a text preset instead. Margins apply globally regardless of that choice.
- Without an inherited style, new books use the default reading font, initially Libron, at 11 pt, 150% line spacing, left alignment, 48 side margin units, 21 top/bottom margin units and hyphenation off.
- Left alignment and justification preserve publisher-centered text, headings and illustrations. Auto keeps all publisher alignment and is the last option in the alignment control.
- [Justification mode](#justification-mode) controls where lines break in justified text. Basic is the default.
- Text size ranges from 6 to 48 pt.
  - After a page turn, changing text size tries to keep the first visible text on screen. It may move down the page as lines reflow. Further size changes keep that same passage in view until you navigate again. If you followed a link or reopened a saved position, Kobalt keeps that location in view.
  - Dragging snaps to evenly spaced marks at 6, 7, 8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 32, 40 and 48 pt.
  - The plus and minus buttons change size by half a point when the current size is below 32 pt, and by one point at 32 pt or above. One-point steps preserve half-point offsets in existing books.
  - A book stores its size in whole device pixels. The label shows the whole, half or quarter point that gives those pixels.
- Kobalt saves margins for all books in units of one pixel at 300 ppi. A given value keeps the same physical size across screens.
- Text and Layout open over the current page without waiting for a preview.
  - After the panel paints, Kobalt prepares the current-section preview in the background. This does not replace or refresh the reading page. A setting change uses that preview and applies when the panel closes.
  - The controls stay enabled while the preview opens or renders. A drag applies its final value on release, and a change made before the preview opens waits for it.
  - Settings opens at once while a draft renders; closing it applies the newest draft and waits only for a preview that has not opened yet.
- The font button's sample follows the displayed page, so a thickness change updates the book and the sample in the same screen update. Switching panels without an edit does not wait for preview work. The font picker loads only the families on its visible page. Outline thickness redraws glyphs without recalculating layout; variable font weight can change layout.
- Opening Settings closes the current menu and its dropdowns. A pending Text or Layout draft stays available and applies when Settings closes.
- Font, size, extra weight, spacing, alignment and hyphenation are saved per book. Margins apply to every book.
- Line spacing ranges from 100% to 300% of the font size.
  - Dragging snaps to evenly spaced marks at 100%, 110%, 120%, 130%, 140%, 150%, 175%, 200%, 250% and 300%. The plus and minus buttons change it by one percentage point.
- Turn on More text size and line spacing options in System > Nitpicks > Typography for finer control. It is off by default.
  - The plus and minus buttons change text size by a quarter point at every size. Below 288 ppi, a quarter point can be less than one pixel. The buttons then skip sizes that look the same, so every press changes the text. Dragging keeps the same marks.
  - Line spacing starts at 80%, with extra marks at 80% and 90%. Letters of neighbouring lines can touch or overlap below 100%. With little or no page margin, the page edge can cut the letters of the first and last line.
  - The choice changes only the controls. When you turn it off, books and presets keep their size and spacing, and the Text panel shows them. The next press of plus or minus goes to the nearest normal size. From a spacing below 100%, plus goes to 100% and minus does nothing.
- Line spacing is saved as a whole percentage.
  - Older saved spacing is converted once to preserve its approximate appearance: 122% becomes 150%, other values are squared and divided by 100, rounded to a whole percent and capped at 300%.
- For a selected variable font with a weight axis, Variable weight selects its designed weight within the font's supported range and reflows the page. Thickness adjusts outlines for every font without changing pagination. It ranges from 0 to +12, with a slider mark and a plus/minus adjustment at every integer.
- If you select a reading font or Kobalt substitutes an unavailable publisher font, light text uses the regular weight or your chosen Variable weight. Heavier weights and italic styling stay available. Publisher Fonts preserves light text when the book's named font is available. [Book normalization](book-styles.md) can normalize light publisher text and raise a selected variable weight below regular.
- Variable fonts show an additional Variable weight slider with marks at the supported endpoints and common weights.
  - Optical size has nonlinear marks within the font's supported range when that axis is available. The two settings are saved independently and can be used together. Variable weight starts at 450, clamped to the font's supported range. Saved book weights take precedence.

- While the Text tab is open, the space between the toolbar and the panel shows a preview of the text at its true size, when that space is tall enough.
  - A Preview section heading, in the style of the headings in Settings, sits above it, and the text has the rest of the space.
  - It starts at the first word of the page that you were reading and ends at the last whole line that fits. If an illustration comes first, Text can start with the passage below it and explains where the preview starts.
  - The reading position stays the same. If a blank or illustrated page has no text for the preview, Text shows a labelled Lorem ipsum sample with the current reading settings.
  - When newer work, such as another preview or a new layout, interrupts the preview before it is drawn, it is drawn again for the current page. This also applies to the Layout preview.
  - On a short text page, such as a title page or the end of a chapter, it continues with the text that follows, so it stays full.

- Appearance changes keep the current page visible for the first second.
  - After one second, a modal and progress bar appear together over the same patterned backdrop as other blocking dialogs. Its single message identifies appearance changes or enabling or disabling Bold Reading.
  - The bar advances through style recalculation, then uses most of its range for pagination. [Rotation and resizing](viewport.md#viewport-transitions) show no modal.
  - Progress updates are limited to one per 200 ms, with phase boundaries and completion reported immediately. The modal closes when the latest request finishes, fails or is cancelled. Ordinary page turns do not show it.

- Bold Reading is Bold Mode, in Settings > Display > Modes.
  - It emphasizes the first half of each word's letters with the selected family's bold face, with the engine's usual fallback when a bold face is missing. Combining marks stay with their letters. Soft hyphens do not start a new prefix.
  - A word split across inline elements receives emphasis only in its first text fragment. Existing bold text, code, mathematics, ruby, vertical text and scripts that need contextual joining or word segmentation stay unchanged.
  - Prefix emphasis applies to Latin, Greek, Cyrillic and Hebrew, including extended Latin and Cyrillic letters and fullwidth Latin text. The setting is off by default and applies to every book. A tap on the cell shows its new state at once, then saves and applies it while Settings stays open.
  - A failed save turns the cell back to its previous state and keeps the previous reading mode. Upgrades keep the saved Bionic Reading setting unless a Bold Reading setting already exists.
  - Thickness and Variable weight are disabled while Bold Reading is enabled; their stored values return when it is off. Turning it on or off keeps the reading position and repaginates the book. Search, selections and links use the original text positions.

- Exit waits for a pending appearance preview and its application before saving the reading position.
  - If the preview cannot open, or the engine rejects the change, Exit can still close the book with the last usable appearance. A settings-file write failure keeps the draft open for a retry.
  - Any failed reader settings save shows a Disk Write Error dialog. Changes that could not be saved stay unapplied. While Settings closes, the dialog also offers [Discard changes](settings.md).

- A full-size SVG that is the only content in a chapter fills the reading area and follows its SVG aspect-ratio and alignment settings.
  - A full-height table that is the only content in a chapter also uses the reading area, including vertically centred verse. Images and tables alongside other content keep their ordinary layout. Tables at chapter starts retain their chapter break with either spacing preference.

## Text presets

- A text preset saves the Text panel's choices: font, size, thickness, variable weight, optical size, line spacing, alignment and hyphenation.
  - It does not save margins or Styling. The built-in presets are Kobalt, Bookish, Modern, Classic and Editorial. Kobalt matches the book defaults. Editorial uses those settings with Amaron. Bookish uses NV Ancizar Serif at 11.5 pt, with 140% line spacing and two steps of extra thickness.
  - Modern is the text of Kobalt in NV Jost. Classic uses NV Garamond at 11.5 pt, with 145% line spacing and two steps of extra thickness. People can rename or delete them.
  - Settings > Defaults > Restore default presets asks first, then brings the examples back as they shipped, after the user's presets, when Settings closes.
  - It keeps the user's own presets; when the list would pass the limit, only the examples that fit return. A profile that already has a saved list keeps it. Kobalt keeps up to 48 presets. New presets go first.
  - Using, updating or renaming a preset keeps its position. Custom presets appear before the bundled examples. Older saved lists keep their custom presets in their existing relative order.

- The Text panel starts with a grey Text presets bar under its top rule.
  - The bar shows on e-readers in portrait and landscape. Phones hide it in landscape. In portrait, the bar shows only when the Text panel still fits on one page with its collapsed bar.
  - Its right cell names the preset in force, or None, and has a chevron. Tapping it shows or hides a row of cards: the first four presets in their saved order, then All.
  - All is a narrow cell, as wide as a toolbar cell, and the preset cards share the rest of the row. Kobalt remembers whether the row is open.
  - A preset further down the list takes the fourth card while it is in force, so cards do not move when you tap them.
  - A card shows Aa in the preset's font, with the preset's thickness and variable weight, and the preset's name. The All icon has the size of the panel tab icons.
  - The selected card has a heavy frame and an inverted name, like the header and footer presets.

- Tapping a card applies its text to the open book, like moving the sliders, and the book remembers the preset.
  - A later change to the text puts an asterisk directly after the preset's name, on the bar and on the card.
  - With the row open, Update and Save as new appear under the cards when the text differs from the preset in force; when it matches no preset, Save as new appears alone.
  - The Update button reads Update selected preset and saves the current text into that preset. The two buttons share the bar equally; on a narrow screen each takes room in proportion to its label, so both labels show in full.
  - Save as new asks for a name and suggest one such as Libron 11.5. Names are unique without regard to case.

- All opens a full screen that covers the bottom tab bar. Its close cell returns to the Text panel.
- A page normally has three rows of two tiles. A six-inch reader in landscape shows two rows of two tiles. A phone in portrait shows three full-width tiles.
- The reader renders each sample in the background with the preset's font, size, line spacing and alignment. The grid scales the sample to the tile width, so the text can look larger or smaller than it does in the book. Portrait previews show a bold chapter heading above the paragraph. Landscape previews show only the paragraph.
  - A page renders each sample once and shows its samples together in one screen update.
  - Finished tiles stay in memory and in a disposable cache on storage, so they render once for a given screen size, theme, font set and sample settings, across books and restarts.
- Opening a book draws no preset tiles. When you save a preset, the reader prepares its preview. An open grid prepares only its visible tiles.
  - If all visible tiles are in memory, the grid shows them immediately. Otherwise it shows the grid first, then all the previews together in one screen update.
- Tap a tile to apply it, or hold it for its actions: an edit cell in the menu header renames the preset, and the rows are Update from current text and Delete preset.
- Save Current Text is always the first tile on the first page. It opens the name dialog, including when the text matches a saved preset. At the preset limit, it explains that a preset must be deleted first.
- Settings > Defaults > Text for new books uses the same grid, with Book default and Same as last book before the presets. A phone in landscape shows two tiles side by side so the sample can show line spacing. Editing or deleting a preset does not change books that used it.

## Fonts

- The font picker shows a compact grid above the navigation tabs, with the book still visible above it.
  - The first choices are Publisher Fonts, Libron and Amaron. The Set default font help button occupies the bottom-right cell of the first Recommended Fonts page on e-readers. Small uppercase captions show the number of usable embedded font families and the default font.
  - When no embedded fonts are available, Publisher Fonts shows its selected serif fallback in its caption. A cell too short for the name and its whole caption drops the first caption lines, so the name keeps a full line.
  - A checkmark marks the selected reading font.

- Phone pages hold six choices: two columns in portrait and three in landscape. Phones omit the Set default font help tile; Settings > Defaults and holding a font remain available. E-reader pages hold twelve choices in three columns, or six columns on a short, wide screen.

- Each name uses its own face.
  - Font names wrap at word boundaries onto two lines when needed. Names that still exceed the available space use an ellipsis. Font-name previews and the selected-font control follow the current reading weight or Bold Reading mode.
  - Captions and the Aa help icon keep their normal appearance. Use the arrows to browse, select a font to preview it in the book, and choose the X to return to the Text panel.

- The default section order depends on the picker. Empty sections are omitted.

| Picker | Sections in default order |
| --- | --- |
| Reading typeface | Recommended Fonts → Kobalt Collection → System Fonts → UI Fonts → Sideloaded Fonts |
| Settings typefaces, including fallbacks and header and footer | Recommended Fonts → Kobalt Collection → System Fonts → UI Fonts → Sideloaded Fonts → Supplemental Fonts (International) |

- The reading picker also shows a saved international typeface under Supplemental Fonts (International) while it is selected for the book or set as the default.

- On Kindle, see [Use and exit](../kindle-install.md#use-and-exit) for the folders Kobalt scans for custom fonts.
- On PocketBook, copy fonts into `system/fonts/` or `applications/kobalt/profile/fonts/` on the USB drive. Both folders appear under Sideloaded Fonts.
- Turn on Show sideloaded fonts first in System > Nitpicks to move Sideloaded Fonts ahead of Recommended Fonts in every picker.

- Recommended Fonts includes Amaron.
- The Kobalt Collection lists families alphabetically by display name. It includes Adelph, Alegreya, Aleo, Alizar, Andada, Appleton, Basker, Bitter, Cartisse, Caslon, Castoro, Clara, Elstob, Erewhon, Halcyon, Membo, Publica, Readerly, Sable, Scarlet, Technical, Yrsa and Zilla Slab.
- UI Fonts contains IBM Plex Mono, IBM Plex Sans, Kalam and Playpen Sans. Noto Serif appears under Supplemental Fonts (International) in the interface typeface pickers. Script-specific and math fallbacks still render book content automatically.

- System Fonts lists TrueType and OpenType fonts installed with the firmware, including Kobo's compressed `QTD` fonts.
  - Encrypted `QTE` fonts are unavailable in the public reader. Kobalt keeps decoded copies in temporary storage for the renderer and font-name previews. It does not change the firmware files or include Kobo fonts in its packages. Unreadable fonts are skipped.
  - Firmware 4 uses Kobalt's private font renderer for font-name previews to avoid loading reading fonts through Qt 5.2. Bundled and sideloaded fonts remain available. Display names omit the `NV ` prefix; saved selections keep the original family name.
- Publisher Fonts keeps the book's own font declarations. If you select a reading font, it also applies to headings and drop caps. The book still controls the size and placement of drop caps unless you [normalize opening letters](book-styles.md).

- Sideloaded fonts can sit directly in `/mnt/onboard/fonts` or in folders up to two levels below it, such as `fonts/Family/static/`. Deeper folders, hidden files and folders, and Kobo's wrapped fonts, such as those in `fonts/kobo/`, are skipped.

- Font pickers hide a KF variant when its matching NV family is available.
  - They also recognize the unprefixed collection families Amaron, Libron, Sourcerer, Cartisse and Readerly. A KF-only family remains available. The current choice remains visible, including a KF choice saved by an earlier build.
  - Opening a picker does not replace saved font choices or change reading data. The reading picker also retains the default font.

- Long press a font, including Publisher Fonts, to make it the default for new books, then confirm the change.
  - On desktop, right-click or press Shift+F10 for the same dialog.
  - The chosen font stays in its normal grid position, shows Default font below its name and becomes the initial font choice for new books when text inheritance is off or no previous style is available. Existing books keep their selected font.
  - Publisher Fonts keeps the book’s font declarations and automatic fallbacks. Long press Libron to restore the built-in default override. The Aa help button uses the current default override inside a circle and always shows instructions when tapped.
  - It does not change the default or the selected reading font.

- Fonts with an optical-size axis show an Optical size slider below Text size. The slider uses whole-point steps and does not change the text size. Fonts use their declared optical-size default, rounded to a whole point. The manual value is saved with the book and restored after reopening. Fonts without this axis hide the row.

## Columns

- In two-column mode, a chapter's total includes the screen containing its final column.
  - If the next chapter starts in the second column, that screen counts toward both chapters. A chapter occupying two full columns and one partial column therefore starts at 1 / 2.
  - The mixed screen can show 1 / 7 for the next chapter. While Hybrid is laying out the book, a chapter can end with one visible column.
  - On the turn that switches to full pagination, Kobalt shows the screen containing the adjoining column. One column can repeat so that the turn keeps every passage in reading order.

- Open Settings > Display > Multiple columns in landscape mode to change the two-column layout.
  - The Display row shows Single column or Two in landscape. Use two columns in landscape controls the reading layout. It applies to all books and starts disabled. When enabled, landscape uses two columns and portrait uses one.
  - Chapter alignment and column spacing stay visible and are disabled while two columns are off. Column spacing ranges from 1.0× to 3.0× the current text size in steps of 0.5×. The default is 1.5×, marked on the slider when selected.
  - An existing saved spacing remains selected. Increasing the text size increases the gap without changing the outer margins. Layout keeps the horizontal and vertical margin controls and rotation.
  - Text flows down each column before continuing in the next, and a turn advances a complete screen. Columns render at their own width without stretching text. Side margins apply only to the outside of the screen.
  - Top and bottom margins apply to every column. Search, links, annotations, navigation previews and saved positions use the complete screen. Column settings are global and do not follow per-book text inheritance.

- Start chapters on a new spread is in the Columns dialog and is off by default.
  - If a chapter starts after a page break, its first page appears on the left in a left-to-right book or on the right in a right-to-left book. The preceding spread can end with one empty column.
  - Turning the page skips directly to the chapter. A chapter heading within a page stays with the preceding text.

## Styling

- Settings > Styling selects global fallbacks for `serif`, `sans-serif` and `monospace`.
  - The bundled defaults are Libron, Legible Next and IBM Plex Mono. Mini packages use IBM Plex Sans when Legible Next is absent. With Publisher Fonts selected, the serif and sans-serif choices resolve generic families and books without embedded fonts.
  - Named publisher fonts and embedded fonts keep precedence. Without a custom choice, books with embedded fonts keep the existing publisher behavior, including previews of chapters without embedded fonts. A selected reading font overrides serif, sans-serif and named publisher families.
  - Code uses the selected monospace fallback, including under an explicit reading font. MathML keeps Noto Sans Math. Missing fallback fonts return to the bundled default when a book opens.

- Settings > Styling groups its choices under Words and letters, Paragraphs, Page breaks, Book normalization and Book content. Words and letters contains Word spacing, Justification tracking, Hanging punctuation and [Lines below text](#lines-below-text). Debug mode also shows [Justification mode](#justification-mode). Page breaks contains Widows and orphans, Page spacing and Pages to adjust.
- Each row has an icon, describes its effect and names its current choice.
  - Tap a row to open its sheet. The sheet is wider than other settings popups, with the usual clearance at the screen edges. Most sheets show a preview, a segmented control or slider, a description of the selected option and a note.
  - The description keeps the height of the longest option's text, so the controls below it stay in place. The sheet stays open while you choose, so you can compare the options. Close it with its close button or by tapping outside.
- Blocking settings popups fade the background and cover it with diagonal lines. The card stays clear. Dark mode uses light lines over a dark background.
- The previews are pages of a short bundled sample, laid out by CREngine on the engine worker.
  - Justification mode shows the same passage in Libron above two radio buttons. A shared note below them recommends Basic if you encounter problems.
  - Word spacing and Justification tracking samples use the book's current typography, including its reading font, size, spacing, margins and theme, and the Styling choices made so far.
  - Page-break samples use a fixed page instead: a six-inch page at the screen's density, Libron at the default size, 140% line spacing and the default margins, justified.
  - Only the theme and the page-break choices come from your settings, so the sample reliably shows single lines at page edges and the gaps they leave.
- Widows and orphans, Page spacing and Pages to adjust draw stored text positions with Libron on the interface thread.
  - These previews are ready when the sheet opens, without waiting for the reading engine. Their fixed illustrations preserve the original text, line breaks and interactions between page-break choices. Word spacing, Paragraph adjustments and Justification tracking still render with the engine.
  - Closing Settings stops unfinished engine samples so they do not delay the book.
- Word and letter settings show the whole lines at the top of the first sample page at full resolution, with paper above and below. The preview scales them down only when a line is wider than the sheet.
- Page-break settings show two pages, scaled to fit.
  - Page spacing outlines the reading area on both pages with a dashed line.
  - Below them, a larger view of the bottom of the changed page hatches the height each option leaves without text: below the last line with Normal, between lines with Expand, and above and below the text with Center.
  - The illustrations retain the original sample’s line positions and spare-space measurements. Each combination shows the original spread where the options differ. When the options look the same, the sheet says so.
- Word spacing defaults to 100% of the font’s space width. Drag the slider from 80% to 120%, with marks every 10 percentage points. The minus and plus buttons change the value by one percentage point. The preview updates when you release the slider or press a button. Word spacing can change line breaks and page count. Justification can still stretch spaces to fill a line, so two values can look the same on justified text. The slider sets the starting width. When a justified paragraph still has wide gaps, [Smart justification](../engines/blaze.md#justified-paragraphs) can also tighten individual spaces slightly.
- Justification tracking defaults to Normal, which keeps normal letter spacing.
  - Its sample is always justified. The sheet's note shows the current alignment and explains that the preference affects all books. Left, centered and right alignment explain that tracking has no effect now; Publisher explains that the book controls alignment.
  - Subtle and More allow adaptive letter spacing of up to 5% and 15% of the font size on loose justified lines. Lines that need no more than the subtle amount look the same with both.
  - The engine adds spacing between eligible glyph clusters without stretching glyphs or changing line breaks. Other alignment modes keep their spacing. Cursive words and CJK glyphs are excluded.
- Widows and orphans defaults to Publisher, which keeps the book's rules and otherwise allows single paragraph lines at page boundaries.
  - Avoid both overrides publisher rules to keep at least two paragraph lines together at each boundary. Allow both overrides publisher avoidance. Avoidance can leave blank space at the bottom of a page and can be relaxed when content cannot fit.
  - These choices apply when Settings closes and persist across books. Custom user CSS can override them with `!important`.

- The Page spacing sheet in Settings > Styling > Page breaks selects Normal, Center nearly full pages or Expand line spacing.
  - Normal is the default and keeps the usual line spacing and top alignment.
  - Center nearly full pages is the recommended adjustment, so it comes before Expand.
    - It moves the prose as one block when its line boxes occupy at least 90% of the reading height. It does not change line spacing.
  - Expand line spacing spreads spare height between lines without changing page breaks or the first line's position.
- When the full names do not fit their segments, as on a phone, the segments read Normal, Center and Expand, and Pages to adjust reads All pages and Widows only; the text below the choices names the full option.
- The Pages to adjust row below it opens its own sheet, which selects All suitable pages or Only widow/orphan gaps with the same preview.
  - It is unavailable while page spacing is Normal. The latter applies only when paragraph protection moves text that would otherwise fit on the page. It has no effect when those rules are disabled or do not affect the page break.
  - Both choices apply to all books when Settings closes.
- Each column adjusts independently. Expansion keeps chapter endings unchanged and limits added leading to 12.5%. Centering can adjust a nearly full ending page.
- Recognized decorative images, headings and figure captions keep their internal spacing while surrounding prose can adjust. The same applies to paragraphs the book centers and spacers that contain a single nonbreaking space. Expand adds leading only between consecutive prose lines, with at least six prose lines and the existing spare-height limits. Fixed content does not count toward that minimum.
- A CSS opening initial or a recognized letter floated to the left in a span at the start of a paragraph keeps that paragraph and the preceding content fixed. Expand and Center can adjust the prose below it. Center requires that prose to fill at least 90% of the remaining height.
- Unknown media, tables, lists, preformatted or vertical text, unrelated floats, visible borders, backgrounds and footnotes keep their protection. Sparse pages stay unchanged. Text selection, links and highlights follow the displayed text.

- Styling prepares each preview when its sheet opens.
  - Opening the Styling tab does not prepare samples. Prepared choices can be reused until settings changes invalidate them or Settings closes.
  - The reader also keeps the laid-out previews of the open book in memory, so a preview that was shown before appears again without a new layout, also after Settings closed and after a change was undone.
  - A kept preview is used only for the same request: the same theme and Styling values, the same varied setting and options, the same page, thumbnail and crop sizes, the same fonts and the same rendering version.
  - Portrait and landscape keep their own previews, at most 6 MiB of image data each; above that, the preview used longest ago leaves first. Pages that are grey in every pixel take one byte per pixel.
  - The previews leave memory when the book closes.

- Styling previews use prose from Alice’s Adventures in Wonderland, chapter I. `assets/samples/words-and-letters.html` supplies Word spacing, Justification mode, Justification tracking and Lines below text. `assets/samples/layout.html` supplies Paragraph adjustments.
  - Keep valid XHTML, with paragraphs and headings directly inside `<body>`. Inline emphasis is supported. The source credit is in each file.
  - The page-break illustrations use `src/app/reader/settings/style_illustration_layouts.h`, which stores typed text and position tables from the original layout sample at 1072 × 1448 pixels with Libron at 46 pixels and 140% line spacing.
  - Words and lines are shared by pages, and pages are shared by setting combinations. Changing the XHTML does not change these fixed illustrations. Each word records a shared text index, horizontal position and italic flag.
  - Each placed line records its shared words and baseline. Font size is stored once. The interface draws the text at the preview resolution and uses the stored line measurements for the enlarged bottom edge.
  - Compare both themes and device sizes with the original captures when editing this data.

- Settings > Styling > Paragraphs contains Paragraph adjustments. Its modal reuses three consecutive paragraphs from the Widows and orphans sample, with wider paper margins. On short, wide screens the preview sits beside the controls. The same diagonal hatching as Page spacing marks the extra gap between paragraphs, excluding normal line leading. Continuation lines show the effect of indentation.
- Each slider starts at Publisher, which keeps that part of the book's formatting. Spacing sets a fixed gap from 0% to 200% of the text size. First-line indent sets 0% to 300%.
- Both sliders snap to Publisher and 25% steps from 0% through 200%. First-line indent also snaps to 300%. Intermediate stops have no extra tick or label. The visible markers keep their original positions. With 12 pt text, a 100% indent is 12 pt. The plus and minus buttons adjust each value by one percent of the text size.
- Releasing a slider or changing the checkbox updates the sample.
- Skip indent at chapter and section starts is checked by default. With a custom indent, the first prose paragraph after a recognized heading, contents entry or scene break starts without an indent. A larger gap and an unindented publisher paragraph can also mark a scene break. Results depend on how the book file is structured.
- Custom spacing replaces vertical margins and padding on ordinary text paragraphs; custom indentation replaces their first-line indent. Headings, centered text, illustrations, quotations, lists, tables, notes, recognized verse and decorated or preformatted blocks keep their formatting. Unrecognized publisher markup can still need custom CSS.
  - Custom spacing keeps the publisher's margins and padding on named scene breaks and on paragraphs with unusually large top gaps compared with their neighbors.
- Paragraph adjustments apply to every book when Settings closes. Styling preview modals stay centered and are no wider than a seven-inch portrait screen, scaled for display density, including on larger landscape screens.

### Justification mode

Basic is the default. To try Smart, turn on Settings > System > Developer > Debug mode, then open Settings > Styling > Words and Letters > Justification mode. Turning debug mode off restores Basic.

| Mode | How it chooses line breaks | What you might notice |
| --- | --- | --- |
| **Basic** (default) | Uses the classic CREngine approach familiar from KOReader. It fits as much text as it can on each line before starting the next. | A long word that moves to the next line can leave wide gaps on the previous one. |
| **Smart** | Compares breaks near the ones Basic chose. It can use automatic hyphenation while balancing the paragraph. | Gaps can become more even. If a line is still very loose, Smart can tighten spaces slightly and may save one line. |

Smart uses dictionary breaks only when the book allows automatic hyphenation or you force it on. It keeps Basic’s breaks for short paragraphs, text beside floats, mixed writing directions and paragraphs that exceed the [search limits](../../src/engine/blaze/UPSTREAM.md#paragraph-breaks-for-justified-prose). It can also keep the original breaks if none of the alternatives improves spacing.

The choice applies across books when you close Settings. It affects only justified text and can change page numbers. Justification tracking controls letter spacing separately.

Smart is experimental. We recommend Basic while we collect feedback. We hope to replace Basic if Smart improves reading quality without slowing down pagination too much on e-readers. We may retire a mode once we decide which one to support.

### Lines below text

In Settings > Styling > Words and Letters, Lines below text draws a line below each line of text, like on ruled paper. It is off by default and applies to all books when Settings closes.

- The sheet has four choices. Its preview shows up to three lines in the book's current typography, on a page as wide as the sheet. The other choices are disabled while the style is Off.
  - The style is Off, Solid or Dotted.
  - Shade is one of five grays, from very light to black. The middle one is the default. The dots use a darker gray than a solid line of the same shade, because they cover a quarter of its length. Dark mode inverts the shade.
  - Width is Text, Margins or Page. Margins is the default. Text stops where the words stop, and Page runs to the edges of the screen.
  - Move down is None, +1 pt, +2 pt or +3 pt. None is the default. It moves the lines away from the text by that distance, which is 4, 8 or 13 pixels at 300 ppi. In vertical text the lines move left.
- The lines are part of the page image. They change no line break, page break or position, and the reader keeps the layout when you change them.
- A line is 2 pixels thick at 300 ppi and 1 pixel at 212 ppi. The grays are steps of a 16-level panel.
- Without Move down, a rule sits where the font draws an underline. A link or underlined word then covers the rule instead of getting a second line next to it. Larger or smaller words inside a line do not move the rule.

These rules decide which lines get a rule:

- Every line that shows text has one, at the same width for headings, quotes, lists, verse, code, centered text and right-to-left text. Indented rules would look like a mistake on a ruled page.
- Blank lines, the space between paragraphs and the bottom of a page have none. The spacing in books varies, so rules there would not line up with the text.
- A line with only an image has none. A line with text and an image has one, behind the image.
- Tables have none, because cells can have borders of their own. Ruby text and floats, such as drop caps and side notes, have none.
- Text beside a float has a rule that stops at the float. Text in a box with a border or background has a rule inside the box. Move down can put the last rule on or below the border.
- In two columns, each column has its own rules. Page adds the outer margins but not the space between the columns, because lines in the two columns can be at different heights.
- In vertical text, the rule is at the left of the column of characters. Ruby of the next column can overlap it.
- Highlights and selections are drawn over the rules.

## Text rendering

- Zero-width spaces and word joiners stay invisible, including when a font supplies a visible control glyph. Missing thin and hair spaces stay blank. HarfBuzz supplies their spacing when the last fallback font lacks the glyph. The source text keeps its original characters and line-breaking rules.

- On Kobo Qt5 and Qt6, plaintext raster images stream from the EPUB ZIP in blocks of at most 64 KiB. Image dimension requests read only the header and send no image body.

- CREngine renders supported MathML directly, including stacked fractions. Noto Sans Math supplies the generic `math` family and default MathML font. When Publisher Fonts is selected, explicit publisher font names remain in effect. Choosing a reading font keeps MathML on Noto Sans Math so operators and fractions use its mathematical metrics.
- PNG, JPEG, GIF and SVG illustrations render in the book. GIF illustrations are static. Images keep their publisher spacing and CSS dimensions without automatic enlargement.
- When an HTML `img` has two positive dimensions, `max-width` and `max-height` shrink both dimensions together to keep the specified proportions.
  - This applies to attribute and CSS dimensions, including SVG files loaded through `img`. This reading compatibility rule differs from browsers that clamp the two specified dimensions independently.
  - Image boxes that fit keep their specified dimensions, even when their proportions differ from the image file. Explicit zero sizes, automatic dimensions and CSS minimum constraints keep their existing behavior.
- An HTML `img` with `object-fit: contain` centers the artwork inside its sized box and scales it proportionally to fit. `object-fit: fill` draws the artwork across the box and is the default.
- Inline SVG keeps its own viewport and `preserveAspectRatio` rules. With Reduce publisher spacing enabled, a one-pixel layout boundary retains positive top margins on leading illustrations.
- Structural CSS selectors such as `:only-of-type` and `:nth-of-type` preserve publisher image spacing and centered text when opening a book or previewing appearance changes. CSS pixel and physical units use the reading screen's density. Inherited paragraph indentation keeps its direction at every text size. Explicit hanging indents remain supported.
- Font-relative equations scale with the reading text. In dark mode, images marked as equations with `data-tex` or `role="math"` invert neutral ink while preserving coloured parts and transparency. Ordinary illustrations keep their colours.

- Dark mode inverts gray and faintly tinted text on gray backgrounds. Text on colored backgrounds keeps its publisher colors and contrast. More saturated text and ordinary illustrations keep their colors.

- Code (`pre`, `code`, `kbd`, `samp` and `tt`) uses IBM Plex Mono, also when you choose a reading font.
  - If the reading font lacks a Cyrillic letter, Kobalt tries Sourcerer first. This also applies to Cyrillic passages in books written in other languages. Sourcerer includes regular, italic, bold and bold italic faces.
  - For other missing characters, including Greek and any Cyrillic letters Sourcerer lacks, Kobalt tries Noto Serif, then Noto Naskh Arabic and Noto Serif fonts for Hebrew, Armenian, Georgian, Devanagari, Bengali, Tamil and Thai, followed by Noto Sans Math, Noto Serif CJK and Noto Emoji.
  - Script fonts precede Math so letter shaping uses the text font. Math precedes CJK so shared mathematical symbols use the math font. These fonts cover Greek, Cyrillic, phonetic symbols, mathematics, Chinese, Japanese, Korean, Arabic, Hebrew, Armenian, Georgian, Hindi, Bengali, Tamil and Thai.
  - Noto Emoji draws emoji in one color, including joined emoji and flags. It comes after CJK, so a symbol that another bundled font has, such as `♥` or `☎`, keeps that form. The font picker does not list it.
  - Non-CJK text uses bundled bold faces where available. Noto Serif and Noto Serif Tamil also include italic and bold italic faces. The bundled Noto Serif CJK collection uses regular strokes for weights from 400 through 699. Kobalt adds strokes at 700 (bold) and above. This rule also applies when you select this collection as the reading font. It leaves publisher and user fonts unchanged. Math keeps its regular face.

- Noto Serif CJK uses the inherited XHTML language to select regional glyph forms. Text without a recognized CJK language uses Japanese forms. The bundled Regular collection includes Japanese, Korean, Simplified Chinese, Traditional Chinese and Hong Kong Chinese faces. Font coverage does not enable vertical layout.

- Chapter lists, chapter headers and single-line interface controls use the bundled Noto fallback fonts for characters missing from the interface font.
  - Kobalt shapes and draws this fallback text with its own font libraries. It loads fallback font bytes when text first needs them and shares the CJK collection between its regional faces.
  - Coverage does not depend on the selected reading font or opening the font picker. CFF and collection fonts also use this path for font-picker samples and search excerpts, instead of the firmware font driver.
  - Firmware 4 search excerpts use this path for every reading font. Matches stay bold and underlined, and excerpts end between complete lines.

- Arabic and Hebrew text uses FriBidi for right-to-left ordering and HarfBuzz for letter shaping and mark placement.
  - Paragraphs can mix right-to-left text with Latin words and numbers. Without a publisher or reader alignment override, paragraphs align to the start of their text direction.
  - The bundled Arabic and Hebrew fonts also supply missing glyphs in chapter titles and other interface text. Text direction and EPUB page-turn direction are separate; the spine's page progression still controls taps and swipes.

- Word selection in Thai, Lao, Khmer and Myanmar text follows Qt’s Unicode boundaries. A lookup or highlight can select a letter with its vowel marks even when Qt does not identify a complete word.

- The nearest XHTML `lang` or `xml:lang` attribute sets the language for quotes, glyphs, CSS language matching and line breaking. Untagged text uses the default rules.
  - The text language selects the hyphenation dictionary. Untagged text uses the package’s `dc:language` for dictionary selection. CREngine uses libunibreak for Unicode line breaking and its supported CSS `line-break` and `word-break` rules.
  - When the publisher controls hyphenation, `hyphens: manual` limits breaks within words to supplied soft hyphens. The reader can force automatic hyphenation or turn it off.
  - Kobalt bundles every dictionary in the engine’s [hyphenation pattern list](../../src/engine/blaze/data/hyphenation-patterns.txt), including Swedish, classical and liturgical Latin, and the Russian dictionaries with English patterns.
  - Books without a language declaration default to US English patterns. An unrecognized language tag also selects US English patterns. The hyphenation setting still decides whether text is hyphenated.

- Dark mode automatically inverts grayscale illustrations with mostly white backgrounds and white borders. Colored images remain unchanged. A grayscale photograph with a white background can also qualify. This applies to images inside books, including SVGs. Library covers remain unchanged.

- Kobalt always smooths scaled images and draws its own text slightly heavier: menus, panels, Settings, Stats and the header and footer.
  - It does not change the book text, which has its own weight setting.
  - The interface adds 3/256 em to each stroke with the same FreeType emboldening as three steps of the reading weight, and keeps every letter's advance, so no text moves or wraps differently.
  - Displayed app text uses Kobalt’s GUI-thread FreeType, HarfBuzz and FriBidi renderer, including Latin text, dictionary definitions, footnotes, previews and license pages. It owns font metrics, wrapping and pagination. Qt parses rich-text markup without loading external resources.
  - Reading-font bytes remain available even when Qt cannot register a face. Bold and italic are synthesized when the selected face lacks them. The book renderer keeps its separate worker-owned font manager. Opening the Kobalt Library does not register the full reading font collection with Qt.
  - Text fields and the note editor use the same library and fallback faces as labels, so typed text shows in every script that Kobalt has a face for. See [Text fields](interface.md#text-fields).
  - Native operating-system controls keep Qt rendering.
  - Kobalt registers the bundled IBM Plex Sans, IBM Plex Mono and Instrument Serif with Qt unchanged for native controls, and for text fields drawn before the private faces are ready. Qt draws them in the regular weight without the added strokes. Optically centered UI labels, including Back, use the same added weight.
  - Font samples use their explicit preview weight. Search excerpts in the book’s font keep their weight.

- Text controls save the font, size, weight, optical size, line spacing, alignment and hyphenation per book.
  - Layout controls save margins, header and footer choices, and the reading orientation on Kobo and Kindle globally. These choices apply to existing and new books and persist across launches. An existing global choice takes precedence over an old book-specific choice.
  - Before migration, the last text-style snapshot supplies the current margins. If no global header/footer or orientation choice exists, the first opened book supplies its old choice. Margins are stored in 300 ppi units and converted to the current screen density.
  - The advanced text options in Settings remain global. Android continues to follow system rotation.

- Page layout has horizontal and vertical margin sliders. Each slider changes both margins in its pair together. The plus and minus buttons change the margin by 3 units. Dragging stops every 12 units and at the maximum.
  - Both sliders show about ten intervals. Each margin ranges from zero to one quarter of the screen’s shorter edge, rounded down to a multiple of 3 units. Rotating the reader keeps the same value and limit. If copied settings exceed the limit, Kobalt saves the smaller value when you open a book.
  - After the header, footer and progress bar take their space, Kobalt reduces the top and bottom margins if necessary to leave room for about three lines at the current text size and line spacing. If the lines need more than the available height, Kobalt uses zero vertical margins. The slider keeps the selected value so the full margins return when there is enough room.
- Rotation controls ignore input while layout recalculates and keep their current appearance, avoiding an extra refresh for temporary disabled styling. Top and bottom margins add space inside the reading area after the header and footer have reserved their space. The shared margin choice replaces old per-book insets.
- Page layout also has orientation and the Header and footer row. When the book progress line is shown, the footer text uses the same edge spacing as the header.
- On Kobo devices with an orientation sensor, the rotation choices are Portrait, Landscape and Both.
  - Portrait is the default. Rotation labels appear beside the icons when all three choices fit at the normal label size. A narrower row shows icons only, preserving their size and accessibility names.
  - Split buttons use white unselected segments, thin borders and black selected segments.
- Both follows all four sensor orientations. Each lock follows the sensor within its two matching orientations and ignores the other orientations before they can resize or repaginate the book. Flat and undefined readings cancel a pending turn.
- Opening a book keeps a permitted sensor or screen orientation without turning upright first.
- Rotation freezes when sleep is requested, before the sleep screen is ready.
  - Pending turns and sensor readings received during sleep are discarded. Sleep keeps the reading orientation when it is on the same axis as the opening orientation. A quarter turn returns to the opening orientation for sleep.
  - Wake restores the saved reading orientation without requiring movement, including after a quarter-turn sleep handoff. A new permitted sensor reading after wake can correct it if the device moved while asleep.
  - The shared sensor has no immediate polling API, and its cached reading can predate sleep.
- Closing the book returns rotation to Kobo before Home repaints. An active native sensor receives the latest valid awake reading immediately, so Home follows the held orientation without another movement. Without an active native sensor, or when closing asleep, the opening orientation is restored.
- Enabling Both uses the latest sensor reading received by the reader. Existing portrait or landscape preferences become the matching lock, and saved Auto becomes Both. Devices without a sensor keep the four manual orientation choices.

- On Android, choose a font folder in Library > More > Resource Folders. The fonts become available when you next open a book. See [Android resource folders](android.md#resource-folders) for formats and refresh behavior.

## Figures and captions

- A `figure` in normal block flow stays together when its content fits in one page or column.
  - If it does not fit in the remaining space, it moves to the next page or column. Figures that exceed a full page or column can split. Publisher `page-break-inside: auto` can allow a split, and forced page breaks still apply.
  - This rule does not resize images. Floated figures, inline figures and figures inside floats, inline boxes or tables keep their existing layout.

- Later prose stays after the figure. It does not move ahead to fill a preceding gap. This rule does not infer figure groups from plain images and nearby paragraphs.

- Horizontal rules keep thin pixel borders as screen density increases. At 300 PPI, a 2 px top border draws four screen pixels. The default 1 px bottom border draws two. The default gray color stays unchanged. Borders specified in physical or font-relative units keep their normal scaling.
