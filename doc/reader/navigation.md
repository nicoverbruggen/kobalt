# Page turns and navigation

In Chapters, tap the three dots beside Close for publisher navigation.

- Choose Go to printed page, enter a number and tap Go to jump to that page in the print edition.
  - Go is available when the publisher supplied the number. Other page labels lists entries such as Roman numerals. If the book has only those labels, the list opens directly. These labels stay the same when the text size changes.
  - View book landmarks opens named sections such as the bibliography. If the book has no printed page numbers, Go to printed page is dimmed with an explanation. View book landmarks appears only when the book supplies landmarks.
  - From either list, the same menu can take you back to Chapters.

- An illustrated EPUB 3 chapter entry shows the publisher’s alternative text.
  - If the label contains only an image, tap the circled image icon before the page number to view the artwork without leaving your reading position.
  - A text entry can also show this icon when its chapter contains only a single local image, such as a map plate. Kobalt checks up to 128 chapter files of at most 8 KiB each. On Kobo, when the reader opens one chapter first, titles and destinations are ready immediately. Preview icons can appear later, even if Chapters is already open.

- Normal page turns include non-linear EPUB sections, including covers marked as non-linear.
  - Settings > Books > Hide non-linear fragments skips other non-linear sections during page turns. It is off by default. With two columns and hidden fragments, each non-linear section starts on its own screen. Its text cannot share a screen with ordinary text.
  - Links, Chapters and page-number navigation can still open hidden sections; page turns within a section already open remain available.

- Remote page-turn key activity resets Nickel's Bluetooth inactivity timeout while Kobalt is active. Touch page turns do not keep Bluetooth on. Kobalt does not enable Bluetooth or send a periodic heartbeat just because a book is open. When remote activity stops, Nickel retains its normal inactivity shutdown policy.

- While a page turn is running, Kobalt accepts one pending turn.
  - Further turns replace its direction. The current page is painted before the pending turn starts. Opening menus, changing settings, sleeping or leaving the reader discards the pending turn. Opening a book and jumping to a passage do not accept pending turns.
  - Navigate can open as soon as a page turn completes.

- By default, tap the left third of the page to go back, the right third to go forward and anywhere along the full-height middle strip or the title to open the menus. The Mac e-reader previews use the same tap zones.
- When the basic reading menu is open, tap anywhere on the exposed page to close it and stay on the current page.
- Swipe left or right to turn pages. For books whose EPUB spine declares right-to-left page progression, the left third advances and the right third goes back; horizontal swipes also reverse. Explicit Next and Previous actions, keyboard arrows and hardware page buttons keep their usual meanings.
- By default, hardware page buttons follow Nickel's button mapping and its invert setting.
  - Page buttons use the topmost open panel and its page arrows. This includes the sleep screen and text preset galleries, Chapters, Bookmarks, search results, dictionaries, footnotes, settings, font pickers, Stats, header/footer fields, acknowledgments and licenses.
  - Each panel keeps the same wrapping and boundary behavior as its arrows.
- Definition, footnote and license text stops at its ends. Confirmation dialogs block paging behind them.
- While Navigate uses the whole-book layout, page buttons move its preview by one page and the reading position changes only when you confirm the preview. Before Hybrid adopts the whole-book layout, page buttons turn the reading page and refresh the previews while Navigate stays open.
- On PocketBook and Kobo, a remote or keyboard that sends arrow keys can turn pages. Right and Down go forward. Left and Up go back.
  - On PocketBook, Page Up, Volume Up and Previous Track go back. Page Down, Volume Down and Next Track go forward. The firmware must forward these keys to Kobalt. Remapping the built-in page buttons does not change remote directions. While editing text, arrows move the cursor and remote keys do not turn pages.
  - On Kobo, other remote keys, such as Page Up, Page Down, volume and media keys, do nothing.

- Paginated lists and text panels also accept horizontal swipes: swipe left for Next and right for Previous.
  - Swipes use the panel's arrows, including their wrapping and end boundaries. Swiping a list row does not select it. Sliders, editable text, scrolling controls and views with their own swipe behavior keep their gestures. A font hold keeps its default-font action.
  - List swipes remain available regardless of the reading page's navigation setting.

- Settings > Controls > Page navigation opens a choice of Swipes and taps, Taps only or Swipes only.
  - Swipes and taps is the default. Hosts with page buttons also offer Hardware page turn buttons only. This setting controls page-turn tap zones and horizontal page swipes. The menu gesture and the title tap work in every mode.
  - Controls also has the separate option for vertical brightness and warmth gestures. The Controls tab uses a hand icon and sits directly below Display. The same modal has a Reverse swipe direction checkbox, off by default.
  - It flips only horizontal reading page-turn swipes, relative to the book’s page progression. It does not change tap zones, buttons, light gestures or swipes in panels and the Library.
  - The direction can be saved while Taps only or button-only is selected without enabling swipes. Both choices are saved for all books. A saved button-only choice falls back to swipes and taps on hosts without page buttons.

- Settings > Controls > Hardware buttons opens a centered modal for the host's available physical buttons.
  - The row is hidden when the host has no supported buttons. Tap a button in the device diagram or its action row to choose Previous page, Next page or Do nothing. Do nothing consumes the press without turning a page.
  - Cancel discards the draft; Done saves it for all books without waiting for storage on the reading thread. Android labels its controls Volume up (+) and Volume down (−). Menus and Navigate previews keep the host's usual directions.
  - Keyboards, Bluetooth arrow keys, touch taps and swipes keep their existing behavior. Missing or invalid saved button actions retain the host's native direction, including Nickel's rotation and inversion policy.
  - On Kobo, the diagram shows which physical key uses the Button 1 or Button 2 assignment in the current orientation. In upright portrait, Button 1 is the upper key and Button 2 is the lower key.
  - On Kindle Oasis 2 and 3, Button 1 is the upper button in the current grip and goes forward by default. Button 2 is the lower button and goes back. Changing grip swaps the physical buttons. Changing the book orientation in Layout does not change the grip.
  - Invert page buttons in landscape swaps the reading actions in either landscape orientation. This also swaps the native directions for buttons without a custom action. It is off by default.
  - Volume buttons keep their actions in every rotation.

- Settings > Controls > Long press duration sets how long to hold the reading page to trigger a long press. Choose 500 ms (default), 750 ms, 1000 ms or 1500 ms. Increase it if you accidentally look up words when trying to turn the page.
- Settings > Controls > Tap zones offers four diagrams: Left / right (the default), Reversed, Top / bottom and One-handed. On short landscape screens, the four diagrams appear in one row.
  - When the menu tap is enabled, Reversed uses the left third to go forward, the right third to go back and the middle third to open the menu, regardless of the book's page progression.
  - With the menu tap, Top / bottom uses the top 40% to go back, the bottom 40% to go forward and the middle 20% to open the menu. One-handed turns forward when you tap outside the marked center menu zone. Swipe to go back or forward.
  - Choosing One-handed enables Swipes and taps. Taps only and Hardware page turn buttons only are unavailable until you choose another tap-zone preset. Invalid saved combinations fall back to Swipes and taps.
  - Left / right follows the book's page progression; Reversed, Top / bottom and One-handed keep their logical back and forward actions. The title and bookmark corner keep their existing actions in every preset.

- Settings > System > Nitpicks > Controls > Tap to hide header and footer is off by default. Turn it on and tap either the header or footer to hide both. Tap the same area again to show them. The book text, margins, progress bar and bookmark shortcut stay in place. The middle of the page still follows your menu gesture setting.
- Settings > System > Nitpicks > Open reader menu offers **Tap (default)**, **Swipe up**, **Swipe down** and **Tap or swipe (both)**. The combined choice keeps the menu tap zone and accepts both swipe directions. Start either swipe in the middle third of the page width. The title opens the menu unless you use it to hide the header and footer, and the left and right edge swipes still adjust brightness and warmth where supported.
  - With Swipe up or Swipe down selected, the menu tap zone becomes part of the page-turn area. If page-turn taps are enabled, Left / right and Reversed use the left and right halves. Top / bottom uses the top and bottom halves. The midpoint belongs to the right or bottom half. The book's page progression still applies to Left / right. With One-handed, a tap anywhere in the reading area advances the page.
  - Links and the bookmark corner keep their own actions. The Tap zones diagrams show the layout for the current menu setting.

- Non-linear content starts on its own page: spine items marked `linear="no"`, footnote asides and footnote sections.
  - Page turns skip it. A link opens it, and page turns then stay in it until it ends. Page numbers and progress still count its pages.
  - At the last page of the linear text, a forward turn asks whether to mark the book finished.

- Chapters uses the EPUB's table of contents on every platform. Counting and chapter navigation do not require Nickel's chapter layouts or word-count parser.

- Chapters keeps up to 10,000 total entries, including nested entries and headings without destinations.
  - The existing nesting-depth limit remains unchanged. Titles and the current chapter use source positions, so separate starts on the same page stay distinct.
  - If a contents entry links to an opening paragraph just below a matching heading that starts the column, the chapter's title, page count and search scope start at the heading. A heading with its own contents destination stays separate. Selecting an entry jumps to the publisher's link.
  - A position from Nickel or a link can name only the start of a chapter file. The current chapter is then the chapter of the first visible text or image on that page, the same as after a page turn. An entry that you select stays the current entry.
  - Content beyond the entry limit remains readable through page turns and links, but it has no separate chapter-list entry and can retain the last indexed title.

- Nested chapter groups have a plus or minus in a separate cell on the left.
  - Tap that cell to expand or collapse the group. Tap the title to open the chapter. A heading without a destination can still expand its children. Settings > Controls > Chapter List > Collapsible chapters selects Current section, All chapters or Off.
  - Off shows the full indented list without disclosure buttons. Current section is the default and opens the current chapter's ancestors while keeping other groups collapsed. All chapters opens every group and keeps the disclosure buttons available.
  - Expansion stays while paging or resizing the panel and resets when Chapters opens again. Chapter numbers and page numbers keep their original values. Collapsing groups does not change reading progress or Stats.

## Links and footnotes

- Settings > Styling > Book Content > Footnotes below the text shows explicit EPUB notes below horizontal text or after the last column of vertical text. The notes appear on the left for `vertical-rl` and on the right for `vertical-lr`.
  - It is off by default. Supported bodies use `epub:type` note, footnote, endnote or rearnote, the corresponding document roles, individual InDesign `._idFootnotes > ._idFootnote` blocks, or labeled Gutenberg note paragraphs inside `.footnotes > .footnote`.
  - In a Gutenberg group, a labeled paragraph starts a note. The paragraphs, bulleted lists, numbered lists and block quotes that follow it belong to that note until the next label.
  - Groups and numeric links alone do not become page notes. Kobalt controls page-note margins, padding, borders and paragraph gaps. Emphasis, lists, links and equations retain their content and structure. Publisher note-section boxes are removed while page notes are enabled.
  - Kobalt tries to keep each note with its reference. If moving them together would leave more than 33% of the page empty, Kobalt can split notes longer than four lines. The paragraph's widow and orphan rules still apply. Kobalt tries to keep at least two lines on each side of the break.
  - Settings > System > Nitpicks > Typography > Keep footnotes together keeps longer notes whole whenever they fit with their reference on a fresh page. Notes of up to four lines still stay together when they fit on a page. This setting starts off and only affects Footnotes below the text.
  - Popup interactions and the Tappable links choice remain available. Turning the option off restores ordinary page layout. The choice applies to all books. Restore appearance defaults turns it off.
  - With this option on, Fast and Hybrid use whole-book layout for linked page notes so a note can appear beside its reference even when they are in different chapters.

- Standard Ebooks Kobo link wrappers use their publisher border without a second default underline. Ordinary links retain their default underline. Publisher link colors and decorations remain available.

- Hold link text to select its word and open the shared selection popover.
  - Follow link performs the link action directly without another action menu.
  - By default, taps open recognised footnotes in a panel. Taps on other links still turn pages or open the reading menu.
  - Follow link opens a recognised footnote or endnote in an anchored card on e-readers six inches and larger. Cards use the available width on readers under eight inches when they fit above or below the selection. Phones and smaller devices use the full-width panel. Use Expand panel or Collapse panel to switch sizes where both are available. Dictionary lookups and footnotes share the last size. Long notes use page arrows.
    - Text in a footnote panel uses the same font, size, line spacing and alignment as dictionary definitions. These settings are under System > Theming > Dictionary and Footnotes.
    - Kobalt recognises note classes, roles and EPUB types regardless of case, even if the target chapter is not loaded. When Gutenberg notes share a container, the popup shows the selected labeled paragraph and its continuations up to the next label.
    - An EPUB note type or role marks the complete note. If only a `footnote` or `endnote` class marks the first paragraph, the preview can include consecutive paragraphs in the same parent element. They can repeat the same class.
    - Without a note container, the preview stops at the next note, ID, named anchor, heading, section or forced page break. A `doc-backlink` link at the start of a paragraph also starts a new note. Kobo sentence IDs do not start a new note.
    - Without explicit note markup, short numbered or lettered references, Roman numerals and superscript or subscript references can identify a note. A plain `*`, `†` or `‡` also identifies a note if the destination starts with the same symbol followed by a space and text. Links can include images, including image-only references inside superscript or subscript markup.
    - Settings > Controls > Links > Footnote detection applies to taps and Follow link in all books. Standard is the default. It requires inferred notes to follow their references. Include more links also previews inline links to short passages such as index entries and glossary definitions. A preview of an earlier passage stops before the paragraph that links to it. Links back to explicit note references stay ordinary links.
    - In both modes, inferred notes must have readable text and fit within 10,000 characters. Chapter destinations and links that fill a paragraph stay ordinary links.
  - On short screens the sheet grows to leave room for the note above its controls.
    - The reading status strip draws a divider whenever a panel meets its lower edge.
  - Tap Follow link in the footnote toolbar to jump to the linked passage. On narrow panels, only the chain icon appears. Notes without a destination omit this button.
  - Other internal links jump after you choose Follow link.
  - If a link points to another XHTML file in the book and its anchor is missing, choose Go to section to open the start of that file or Cancel to keep reading. If the file itself is missing, Kobalt shows the usual unavailable message.
  - Return to passage appears as a footer row only while the reading menu is open.
    - Closing the menu keeps the saved passage. The row shows an undo icon, Return to page followed by the current page number of that passage, and a small uppercase caption naming the original chapter. Its close button discards the return position.
    - The row offers the most recent saved passage on another page. If all saved passages are on the current page, the row is hidden. It appears again on other pages, also after a text size change.
    - After a layout change or when Hybrid finishes counting pages, the number updates to the page that contains the saved passage. You can still return to the passage while Kobalt looks up its page number.
    - A jump from Chapters, from its landmarks or to a printed page saves the page you left in the same way.
- For a web link, Kobalt opens a centered confirmation modal with the full URL and asks whether to open it in the browser.
  - Choose Open to open an HTTP or HTTPS link in Kobo's built-in browser or the Android or desktop browser. Choose Cancel to keep reading. If the browser is unavailable, the URL stays visible and Open is disabled.

- Settings > Controls > Links includes Tappable links with three choices: Footnotes only, Footnotes and links, and Always require long press.
  - Footnotes only is the default. Always require long press keeps page and menu actions on link taps. Footnotes only uses the same note detection as Follow link. Footnotes and links also includes passage, website and unavailable links.
  - The choice applies to all books and survives a restart. Links keep their existing styling in both themes. Kobalt's default link style is underlined; a publisher can override it. Enabling direct taps does not change pagination.

- Tap a footnote reference or within its circular target to open its panel.
  - Only references narrower than their height get circular targets; wide footnote links keep their text-sized targets. Each circle is centered on its reference and has the same height as the link highlight rectangle. This gives narrow references extra space on either side.
  - A page turn computes the hit regions of its visible links. The reader recognizes explicit note references from their markup. When you select an unmarked internal link, it checks the destination, identifies inferred notes and builds the popup for the selected note. In Footnotes only mode, a tap on an ordinary passage keeps its page-tap action. With Standard detection, the reader first checks the destination markup. It lays out the destination if the link looks like a note reference, the markup identifies a note or the publisher’s CSS could mark one. For a direct tap, the reader highlights an unmarked link once it recognizes the note. If the destination is unavailable, the reader keeps your place and shows a message.
  - Exact link text takes priority; overlapping footnote targets choose the nearest reference rectangle. Other links keep their text-sized targets for passage navigation or website confirmation.
  - Direct taps take priority over page tap zones and the bookmark corner, including when page-turn taps are disabled. Taps outside these targets keep the configured page, menu and bookmark actions.
  - Direct taps are inactive while reading controls are open or annotation mode is enabled. Long presses keep word selection, dictionary lookup and Follow link.
  - Highlight links remains available in all three modes unless hidden in Settings > System > User Interface > Hidden features.

- Kobalt keeps the book’s link styling.
- When reading controls are open and Highlight links is not hidden, pages containing links show a compact Highlight links button with the link count above the scrubber or bottom tabs. Tap the button to reveal the links: each link gets a gray background and an outline.
- Narrow note references and narrow unmarked internal links use circles for both the highlight and the tap target. The reader checks the destination only when you tap. Wide links, explicit passage links and websites keep rectangular highlights. Where tap targets overlap, exact link text wins. Otherwise the tap selects the nearest link text.
- Pressing a revealed link slightly changes its gray highlight until release. Highlight links accepts taps only: holding does not select text, and swipes and annotation shortcuts are inactive. Releasing a stationary press follows the link; dragging cancels it.
- Tap a link to follow it; the reading controls stay closed.
- Reveal mode hides the normal toolbars so they cannot cover links. The instructions use the header strip, or the footer strip when the header is too small. They use the strip’s typeface and text size.
  - “Tap a highlighted link to follow it” shortens to “Tap a link” when space is limited. If both instructions still do not fit, only “Tap elsewhere to exit” remains.
- Tap anywhere except a link, the label included, to leave reveal mode. You return to the reading page with the toolbars closed, after opening highlight mode from the controls. The dismissal tap does not also open the controls or turn a page.
- With Toggleable annotation mode selected and highlighting off, a long press on link text selects the word under your finger and opens its selection popover. Dictionary, Follow link and Clear selection share one connected row. Dictionary opens only when chosen. Enable highlight mode in the reading menu to select text to annotate.
- With Quick annotation mode selected, holding a word starts a highlight. Its menu includes Follow link when the selection touches a link.

## Search

- Search uses [Nickel’s keyboard](interface.md#keyboard) on Kobo, Kobalt’s keyboard on the desktop, Kindle and PocketBook, and the system keyboard on Android.
- Search in the reading menu opens an empty field with Whole book selected. If the last search found matches, Show previous search results restores its query, options, scope and results page. Submitting a new search replaces those results. In Hybrid mode you can search while the page count is pending. Search uses the chapter text until a whole-book layout is available for a new query.
  - The scope button beside the query shows the icon of the selected scope and opens the Search in radio list. Each radio row shows the same icon on the right. It also offers Current chapter, Up to this page and After this page.
  - A section header below the search box shows the selected scope and the match count. For example, it can show “8 matches up to this page” or “118 matches after this page”. Reopening results keeps the original page and chapter. Submitting a different query sets the search scope and return position relative to the page you are reading. Up to this page includes the displayed page and clips excerpts at its end. After this page starts on the following page.
- Search delivers all matches in background batches and resolves excerpts and page numbers on the worker only for the visible results page. Chapter captions use the existing chapter list. Only the current results page retains resolved details; browsing another page resolves its details on demand.
  - When Hybrid finishes counting pages, Search updates the visible page numbers and the return page without repeating the search.
  - Tap the result-page counter to enter a results page number when there is more than one page. The first result appears immediately.
  - Search updates the list as soon as the first page of matches is available. While scanning the rest of the book, it updates the count and pagination every two seconds. Completion updates the total immediately.
  - After opening a match, open the reading menu and tap Return to search to reopen the same results page. The close button on the row discards the shortcut. If the search was still scanning, it starts again and returns to the saved match as soon as it finds it. After a resize, the results page may fit a different number of rows.
  - Return to original position appears above the page controls with the first matches. The page number sits on the right or below the label if space is limited. It closes Search and goes back to where you started. The back arrow closes Search and keeps your current reading position.
- The Kobalt keyboard follows the reader's light or dark mode. It usually takes a third of the screen height and can use up to half on short screens. Switching from four rows of letters and controls to five rows of symbols and controls keeps the keyboard the same height.
- On Android, Search keeps the capitalization you type.
- Submitting a query closes the keyboard and stops editing the query. Tap the query to edit it again. If the layout changes while Search is open, Kobalt restarts the query after the new layout is ready and replaces its results, including completed results.
- Opening Search prepares searchable text on the engine worker while the user types. Queries reuse this in-memory text and its source-position map; they do not scan rendered pages. Preparation and matching yield between worker batches. Layout changes discard the prepared text. Closing Search or submitting another query cancels the previous search.
- By default, Search ignores case and matches parts of words. Tap the sliders beside Search to turn on Whole words only or Match case. Apply runs the query again. The options reset with the search panel when you close the book or change the interface text size. Changing Match case rebuilds the prepared text on the worker.
- Search matches ligatures such as "ﬁ", non-breaking hyphens and zero-width characters as typed. A match can span changes in text style. It stops at a visible line break (`<br>`). Result excerpts show that break as a space.
- Selecting a result highlights the match until the displayed page changes.
  - Page turns and typesetting previews clear this temporary highlight. Each result shows its page and chapter, and an excerpt in the font the book is displayed in.
  - With Publisher fonts, the excerpt uses the book's own face when it is a bundled, built-in or sideloaded font, and Libron otherwise.

- The search scope caption shows the match count with the selected scope.
  - While scanning, counts say “so far” and result-page totals say “at least”. Search keeps the same clock-and-battery strip as Settings, with its toolbar and match-and-scope caption below it. Completion shows exact totals. A stopped search keeps partial totals.
  - The bottom counter shows result pages, not EPUB pages. It shows “Page 1 of 1” for a single page and stays hidden when there are no matches. Counts and page numbers use digits without grouping, for example “1065 matches” and “page 1065”.
  - The match count uses singular or plural text.

## Main text

- Hold a row in Chapters to mark the start or end of the book. Marking an end includes the selected chapter and its nested entries. Files that the contents do not list, such as the later parts of a split chapter, belong to the chapter before them.

- Mark as start and Mark as end appear first. An unavailable mark is dimmed. Restore actions appear below the divider. The resulting start must precede the first excluded passage. This also applies to boundaries supplied by the EPUB and to passages on the same page.

- A pennant marks the start and a checkered flag marks the end. If one chapter marks both, both flags appear beside its page number. Hold a row again to move a boundary or restore its default. A short tap still opens the chapter.

- A multi-book volume has one active main-text range.
  - Set it to the book you are reading. When you reach the next book, mark its start. Moving a marked start forward restores the publication’s default end in the same step.
  - Without a declared end, the range extends to the end of the volume. You can then mark the end of the new book.

- The main text starts at page 1 and reaches 100% on its last page.
  - Search results, Return to original position, Return to page, Bookmarks, Annotations, the words of a book and the page graph in the sync dialog use the same numbering as Chapters and Navigate. If you enable publisher page numbers, the reader uses the publisher’s label where available.
  - Pages before and after the main text each start a separate count. In Settings > System > Secondary page numbers, choose uppercase Roman (the default), lowercase Roman, Arabic numbers, lowercase letters, or section-prefixed numbers (F1 or B1).
  - Each option shows examples for both sections. The choice applies to all books. You can read, bookmark and resume any of these pages. EPUB 3 body and back matter and EPUB 2 guide references can supply the defaults.
  - For EPUB 3, Kobalt includes an adjacent prologue before the main text and adjacent epilogues after it when the publication identifies them with a structural type or a landmark. It stops at intervening content or a non-linear spine item. A prologue in a preview after the story does not extend the end. Chapter titles alone do not move either flag.
  - When the publisher marks an XHTML body as a chapter, a glossary inside it does not by itself end the main text. Without a declared boundary the reader uses the corresponding end of the spine.
