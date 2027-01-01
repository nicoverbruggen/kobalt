# Settings

Closing Settings saves the draft, including choices confirmed in a popup. Some controls, such as dark mode, also update the reader immediately. Outside Settings, Kobalt saves confirmed changes in the background. While Settings is open, it saves changes that already took effect when the device goes to sleep or the app goes to the background. The rest of the draft stays unsaved until you close Settings. If a save fails, Kobalt shows an error and keeps the changes for retry. When this happens as Settings closes, the error also offers Discard changes. It closes Settings and returns the reader to the saved settings, including settings that already took effect. OK keeps Settings open.

On Kobo, Tolino and PocketBook, System starts with System Integration. You can choose your default reader and show or hide Kobalt's Library independently.

- Feature Visibility follows it. Do not show book cover while opening is under Nitpicks and is off by default. Select it to use the Kobalt logo while opening and reopening books. This global choice also applies to the built-in reader handoff screen. Sleep screens keep their own settings.

- On Kobo, open System > Power Savings > Battery information. You can view battery use with Debug mode off. Tap the graph to refresh the readings. Tap an estimate for its calculation or an activity in either list to see what counts. Activity details compare the current period, totals saved before startup and overall use. The hourly history covers the whole device.
  - Last 24 hours plots saved and current battery levels. A single dot marks an isolated reading. Shading below the line marks sleep and charging. Charging has a stronger shade and a lightning bolt. The chart groups charges separated by less than five minutes, then hides charging marks for periods shorter than one minute. The line through a grouped charge can skip small steps of up to one percentage point. Charging totals include every connection and exclude time unplugged. A dotted line connects readings during sleep, including sleep while charging. Gaps in the line indicate missing readings, a restart, a clock change or USB export without confirmed charging.
  - The Battery estimates section compares the last 48 hours, 7 days and 30 days side by side. Each cell shows how long the current charge should last at that pace, how much of that time you could spend reading and the average daily drain. Tap a cell to see how much time Kobalt observed on battery.
  - Kobalt waits until each period has elapsed, with at least 75% of the time observed on battery and at least two percentage points of drain. Kobalt approximates partial hours at both ends of each period. A reading estimate also needs an hour with a book open and reading activity data for at least 75% of the period. Until then, Kobalt can show the total time left without an estimate for reading.
  - Overall battery usage includes the current session and [saved totals](../storage.md#battery-history). A total can exceed 100% across charges. Charging includes time plugged in at full charge.
  - Since startup changes to Since unplugging when Kobalt sees the device leave external power. Each list sorts activities by the Used percentage for its own time period, highest first. The largest value in each list fills its bar.
  - Both lists show Kobalt, Home screen, Built-in reader, Store, Other and Sleep. Standby between page turns counts toward the visible screen. The Standby row shows that time again for reference. Only older records assign battery use to Standby. Supported devices report fractional drops. Other devices use whole percentages. A dash in Used means there was no measurable drop to assign to that activity. The hourly rate appears after at least one hour and two percentage points in that activity. [Mixed use](../power-mechanisms.md#battery-use-on-kobo) counts drops that could belong to more than one activity. Those drops count toward the daily estimates and appear below the ranked activities.

- On Kobo, open System > Power Savings > Disable standby.
  - It is off by default. Selecting it opens a confirmation that warns about reduced battery life and says it may help with intermittent freezes or missed page turns. Cancel leaves standby enabled. Confirm selects the setting; closing Settings applies and saves it.
  - Clearing the checkbox restores standby without a warning. The setting affects standby while reading, not the sleep screen, closing a book, USB export or shutdown.

- On Kobo and Tolino, the System tab sits above About.
  - Open books automatically in Kobalt controls which reader opens supported books from My Books. The same choice appears as Open books in Kobalt under More > Settings > Manage Kobalt. Turning it off keeps the current book open.
  - Turning it off in Kobalt asks “Open books in the built-in reader by default?” The dialog explains that a long press offers Read with Kobalt. Cancel or close Settings without an answer to keep it on.
  - Turning it on, and changing the default in Manage Kobalt, apply without a question. A failed save keeps the previous selection.
  - [Show Kobalt Library](library.md#kobo-and-tolino) appears below the default reader in both places when the firmware supports the Kobalt tab. It is off by default. Kobalt updates the tab and the reader’s top left button as soon as it saves the change. You can keep reading without restarting. If the save fails, the switch returns to its previous setting. The tab does not require Debug mode.
- On PocketBook, **Open EPUB books in Kobalt by default** controls the EPUB and EPUB3 associations. **Show Kobalt Library** controls whether Applications > Kobalt opens the Library or the launcher. Settings in an open book take effect immediately, including the Library or Back button.
  - **System Integration** offers both choices on the first launch from Applications if you have yet to choose and Kobalt is not already the default EPUB reader. Opening a book first skips the offer. You can always open System Integration from the launcher or the Library's More menu. Choose **Continue** to open the Library, **Finish** to save and return to the launcher or **Cancel** to discard changes.

- Settings uses section headings within Display, Controls, Defaults, Styling and System. Defaults contains new-book choices, fallback fonts and Restore defaults. Styling contains text spacing, page breaks, book normalization and Book Content. Dictionaries keeps its existing installed and available groups; About keeps its identity and version block.
- Settings fills the screen below the top toolbar and covers the reading tab bar while open.
- Search settings opens from the magnifying glass in the Settings header outside Zen mode. Type one or more words in any order. Results update as you type. Search ignores case. In titles and descriptions, Kobalt accepts one mistyped, missing, extra or transposed letter in a search word of four letters or more. You can also use part of a section name if you spell it correctly.
  - You can type while Kobalt checks which settings are available. If you see Searching…, the results will appear together for the latest text you entered.
  - Tap a result to show its tab and page. An arrow labeled HERE IT IS points to a gap in the row, or to its edge if the row is full. Tap anywhere or leave the page to dismiss the arrow. The tap also works as usual. The Dictionaries result opens the whole tab and has no row to mark. The setting does not open or change. Back from search returns to the previous page.
  - Search skips hidden rows and tabs, current values and individual dictionary downloads. It does not open dialogs to search their choices. Search for a feature name such as Recent books to find the Hidden features checklist.
- Long settings pages use the shared Previous and Next pager below the list, with a page count. The pager has the same width as the list. The tab rail keeps the full panel height and does not shrink when the pager appears.
- A window narrower than 3.4 inches shows the sections as a list instead, each row with its icon beside its name.
  - Choosing one opens its page at full width, with the section name as the title and a back cell in place of the close cell; back returns to the list.
  - Settings opens on the list; a section that is open when the window turns narrow stays open.
- A window shorter than 3.4 inches keeps the rail but puts each icon beside its label, so every section fits its height.
- Complete rows stay together where they fit, and section headings stay with their first option. The two Typography options in Nitpicks share a page.
  - Content taller than one page continues on the next page. Previous is disabled on the first page and Next on the last page. Short tabs hide the pager. Changing tabs starts at the first page.
  - Resizing keeps the current page when it remains available.

- Settings replaces the toolbar action row with a Settings heading and a close cell on the right, as in Text Presets.
  - The heading uses the same Kobalt typeface and bottom rule as Chapters. The section tabs stay on the left. Reading actions stay hidden until Settings closes. The close cell applies the draft and returns to the reader.
  - A double tap cannot continue through to the Settings button below it. Paged lists show an italic More on the next page hint with a down-right arrow in unused space when another page follows and the hint fits.
  - The hint never takes space from rows or appears on the last page.

- On a host that can switch radios, the heading has a Wi-Fi and Bluetooth cell left of the close cell. It shows a Wi-Fi icon and, on a device with Bluetooth, a Bluetooth icon. Each icon has a slash while its radio is off. It is dimmed while the radio is on without a network or a connected device, and at full strength while connected. It hides with the close cell while a section or Theming is open. Hosts without radio control, such as Android, do not show it.
  - A tap opens the Connections sheet. The cell never switches a radio by itself. Its icons keep their previous state until the sheet closes.
  - The sheet has the same header as the Sync mode sheet, with a bold title and a close cell. Below it, Wi-Fi and Bluetooth each have a row with an icon, a caption and a toggle. The Bluetooth row is missing on a device without Bluetooth. Close or a tap outside the sheet closes it.
  - Tapping a toggle shows its busy state before Kobalt asks the host to switch the radio. The track shows the dimmed backdrop's diagonal lines, a hollow knob moves to the new side, the caption says Turning on… or Turning off… and taps do nothing until the host reports the new state. After 30 seconds without the new state, the row shows whatever the host reports.
  - On Kobo firmware 4, Bluetooth needs Wi-Fi, as in Nickel. A line joins the two icons and no rule separates the rows. While both are off, the Bluetooth caption says that turning it on also turns on Wi-Fi, and turning it on makes both rows busy. Turning Wi-Fi off leaves Bluetooth on. On firmware 6 the two radios are separate.
  - While a radio is on, its caption says Connected, or On, not connected. For Bluetooth, connected means that at least one device, such as a page turner, is connected. The desktop simulator never connects a Bluetooth device.
  - The desktop app has no real radios. Debug > Simulated radios chooses whether it behaves like Kobo 4.x, Kobo 4.x without Bluetooth, Kobo 6.x or a host without radio control, which is the default. Slow radio changes keeps each change busy for 3 seconds.

- Unsupported settings remain visible with a description that says they are disabled on this device. Settings rows turn gray while pressed, including toggle rows. Settings choice dialogs dim the rest of the screen until you choose an option, tap outside the card or press Back. Their cards stay opaque.

- Pop-ups use the same heading and body text styles. Confirmation buttons use the same height and spacing. Font-section headings have a gray background, and the font panel has the shared thick divider only at its top.

## Settings tabs

- Display: Modes comes first and contains [Zen Mode](interface.md#zen-mode), off by default, Dark Mode and Bold Mode. User Interface follows with Text size; see Theming below.
  - On a page up to 3.2 inches wide, such as a six-inch screen or a phone in portrait, the three modes sit side by side in one row of equal cells, split by divider rules. Each cell has the mode's icon at the top left and a check box at the top right, then the mode's name and a short subtitle. The icons stay the same and only the check box shows whether a mode is on. A tap anywhere in a cell turns the mode on or off, and the cell shows its new state before the mode applies. A subtitle that does not fit on one line wraps, and every cell in the row takes the same height.
  - On a wider page, such as a seven-inch screen or any screen in landscape, each mode is a regular Settings row with its icon, name and subtitle, and the check box on the right. Turning the screen changes the shape and keeps each mode's state.
  - The other rows have an icon beside their title. Page layout contains Multiple columns in landscape mode. At standard text size, the Display tab fits on one page on a six-inch screen in portrait. In Zen Mode, Settings shows a short page of its own instead of the tabs.
  - Screen Refresh includes the cleanup interval on Kobo and Kindle devices with refresh support, and on BOOX devices with a working refresh API. Desktop shows the cleanup interval for testing.
  - Page animations apply only while reading in Kobalt. A handoff to Nickel uses Nickel's own page turns.
- Controls: Navigation contains page navigation, hardware buttons when available, tap zones and long press duration.
  - Each Controls row has an icon beside its title. Reading Menu follows Navigation and contains Default menu style. Links contains Tappable links and [Footnote detection](navigation.md#links-and-footnotes). Annotations contains Highlighting, which chooses Toggleable annotation mode or Quick annotation mode. The Annotations section is hidden when the feature is hidden.
  - Chapter List follows Annotations and contains Collapsible chapters. The frontlight edge swipe controls follow Chapter List. More accurate rendering includes the Navigate slider and book map.
  - Hybrid rendering, until it has the whole book, shows a chapter slider, chapter buttons and adjacent page previews. Minimal annotation mode is hidden for now; saved preferences remain in effect.
- Defaults: New Book contains Text for new books.
  - It opens the text preset grid with Book default, Same as last book (the default) and every text preset, each as a sample paragraph. It applies to books without saved text settings. Layout settings apply to all books.
  - Default Global Font contains Default font, which includes Publisher Fonts and selects the same new-book font as Make default in Text. Existing books keep their selected font. Restore book defaults, Restore appearance defaults and Restore default presets share the Restore defaults section.
  - Each asks first and applies when Settings closes. If you restore both appearance and book defaults, the last confirmation determines this book’s text. The appearance reset still applies to the interface and margins.
  - Restore book defaults returns the open book's font, size, line spacing, alignment, weight, optical size and hyphenation to what a new book would start with now, following Text for new books and the default font.
  - When Text for new books is Same as last book, it restores Book default instead, because the last book is usually this one. Margins, Styling and other books stay as they are.
  - Restore appearance defaults resets the theme, interface fonts and display preferences, and returns the open book's text to Kobalt's defaults; other books keep their text.
- Under Defaults > Fallback fonts, choose the serif, sans-serif and monospace typefaces for books that request a generic font.
  - See [Fonts](typography.md#fonts) for the picker order. Font names preview their own face. Each page loads only its visible families. The typeface popup shows radio buttons in two columns on e-readers and one column on phones in either orientation.
  - The popup fits the rows on that page. Typeface selection rows, including Default font and the UI typefaces, show an Aa preview in the selected face before their chevron. Default names the bundled fallback and restores it.
  - Choices apply when Settings closes and persist across books. They resolve generic font families and books without embedded fonts. Named publisher fonts and embedded fonts keep precedence, and a reading font selected in Text keeps its override for non-code text.
- Dictionaries: browse, install and remove downloaded dictionaries. This tab is available on Kindle, PocketBook, Android and in the desktop app's Fill window mode.
- Styling: Words and Letters, Paragraphs, Page Breaks, Book Beautifier and Book Content group the book-formatting choices.
  - Debug mode adds [Justification mode](typography.md#justification-mode) under Words and Letters. Preview the same passage with Basic or Smart. Justification tracking is always available.
  - Open [Lines below text](typography.md#lines-below-text) under Words and Letters.
- Sync: account, book matching and sync mode. On Kobo, Kindle and PocketBook, [Automatic sync](sync.md#automatic-and-manual-sync) includes sleep and wake and the Wi-Fi choice for sync while reading.
- System: Each row has an icon beside its title. Unsupported options remain visible and explain why they are disabled.
  - System Integration comes first on supported devices, followed by Feature Visibility, User Interface, Sleep and Power, Dictionary and Developer. Rendering engine is the first row in Developer.
  - [Use grayscale across your Kobo](display.md#grayscale-on-kobo) appears under System Integration on supported Kobo Clara Colour and Libra Colour readers. It starts off. The first time you enable it, confirm with Use grayscale. Closing Settings applies the saved value. Nickel's More > Settings > Manage Kobalt saves the same choice directly. Restore appearance defaults turns it off.
  - Sleep and Power contains the sleep and power-off design, the session timeout, Hide this book while asleep and Power Savings.
  - Power Savings opens a submenu. All devices offer Hybrid engine pagination. Supported Kobo devices also show Battery information and Disable standby. On supported Kobo firmware 4 devices, Smart Wi-Fi power saving appears above Hybrid engine pagination. Back from Battery information returns to Power Savings. Back again returns to the Power Savings row in System.
  - Open Nitpicks below Theming in User Interface. Controls contains [Open reader menu](navigation.md), [Tap to hide header and footer](navigation.md), [Immediately save highlight](annotations.md), and [Page turn refresh strength](display.md), which appears on supported i.MX and MediaTek Kobos, on supported BOOX devices and in Desktop for testing. Progress and time remaining contains Ignore inactive reading time (on by default), [Never ask whether the book is finished](progress.md) (off by default), Reading time in status bar, Time remaining format and Progress percentages. Page numbers contains Secondary page numbers and Always display publisher provided page numbers. Startup contains Do not show book cover while opening. Typography contains Show sideloaded fonts first, [More text size and line spacing options](typography.md) and [Keep footnotes together](navigation.md#links-and-footnotes). All three start off.
  - Under User Interface, Theming opens at full width. Back returns to the System page where you opened Theming.
  - Find Hide labels in tabs in Nitpicks at the end of Theming. It hides the bottom tab labels and centers their icons while retaining their size and accessible names.
  - Text size is in the same section and on the Display tab. Both rows show the size in effect and open the same dialog. Screen zoom and book text keep their size.
    - The dialog sets the interface text size from 100% to 125% in steps of 5%, with a preview of two rows at the chosen size. Apply saves it. Cancel or a tap outside keeps the size.
    - Icons in cells grow to 110% at 125% text size. The reading page and preview keep the header and footer sizes you chose in [Header and footer](interface.md#header-and-footer).
    - The platform's size is 125% with Kobo Large Print or a larger system text size on desktop and Android, and 100% otherwise. The dialog says so in a line below its slider. The size follows the platform until the reader applies a different one. A size chosen in Settings then overrides the platform's and stays when the platform's size changes.
    - Apply saves Settings and rebuilds the menus and panels at the new size. Settings keeps the Text size row in view, and the screen flashes once. Your reading position stays the same.
    - If the reader is busy, Settings stays open at the current size until the reader is ready. If you tap in Settings or press a key there while you wait, the new size takes effect when you close Settings.
    - Restore defaults clears the chosen size, so the platform's size applies. The reader builds its controls again at that size after Settings closes.
  - Softer dividers reduces the contrast of row separators in menus and panels when Settings closes. The standard contrast is the default.
  - Color theme is available on Android color displays. Kobalt identifies BOOX color panels by model and assumes other Android devices have color displays. Grayscale, Blue, Sage and Sepia set the colors for the reader, Library and opening screen in both light and dark mode. Choosing Blue, Sage or Sepia sets Accent Color to Default, which uses that scheme's accent. You can then change Accent Color separately.
  - Icon Style offers Plain, Tiles, Rings, Soft disc, Keyline and Inset badge. Accent Color starts at Monochrome. The other choices are Default, Color Variety, Nickel Red and Nickel Blue. Default uses the selected Android color scheme's accent, Nickel Red on color Kobo readers, Nickel Blue on color Tolino readers and regular blue on other color displays. The selection applies to the main reader and Settings tabs, the Stats chart, and [Activity](progress.md#activity) charts and earned milestones. Toolbars, chapter arrows and Library controls use the interface palette. On black-and-white screens, Accent Color shows Monochrome and the picker is disabled. The Accent Color row and picker show one dot for a single color or three dots for Color Variety.
    - See [Fonts](typography.md#fonts) for the interface typeface sections. The font button in Customize header and footer opens the same picker. Each palette has light and dark colors for interface text, dividers and section headers.
    - The reading header and footer use the same paper color as the page.
  - Changes appear immediately. A choice that changes the interface fonts restyles every control, so Applying theme... shows with a progress bar until it is done. Editing the icon style, accent color or sans-serif typeface updates the current look. Close Settings to save.
  - Main UI Typography offers UI Typeface (sans-serif), UI Typeface (monospace) and UI Font Weight. UI Font Weight adds 0, +2, +4, +6 or +8 thickness steps to interface text. It defaults to 0.
  - Header and Footer offers UI Typeface and UI Font Weight. Its weight adjusts the two reading strips independently and defaults to +2.
    - The Main UI row and picker preview Sample in the selected UI typeface. The Header and Footer row and picker preview Sample / SAMPLE in the selected header and footer typeface. Its picker uses the current header size.
    - Default restores the bundled fonts. These choices do not change the book font.
  - Kobalt keeps the chosen interface typefaces in memory, so interface text never waits for storage.
    - An interface typeface family must use less than 5 MiB across all its files. The main, monospace and header and footer pickers leave out such bundled and built-in families.
    - Sideloaded ones stay in the list, disabled, with the description Font disabled due to size limitations. A saved choice that is too large uses the default typeface.
  - System > Dictionary contains Automatically save looked-up words and Web search provider. Choose DuckDuckGo Lite or Google for the dictionary’s Search the Web action. DuckDuckGo Lite is the default and works without JavaScript.
  - Theming > Dictionary and Footnotes contains Font, Font size and Text alignment. These settings apply to dictionary definitions, definitions in My Words and footnote panels.
  - Font defaults to the current book’s resolved body font and its normal reading-font fallback.
    - With Default, definitions and footnotes use the higher of the book’s Thickness and the added weight in Main UI Typography. Choosing a font explicitly uses only UI Font Weight, even when you select the same font as the book.
    - The font and size previews show this weight. When the book is heavier, the UI Font Weight picker explains which choices can change definitions and footnotes. All choices still apply to the interface.
    - Only the added steps count. Variable weight, the base weight of the interface and Header and Footer settings do not affect this calculation. Bold Reading suspends the book’s Thickness. Without an open book, My Words uses UI Font Weight.
  - Text alignment offers Default, Left, Center and Right. Default follows the source formatting.
  - Font size offers Small, Standard, Large and Extra large at 80, 100, 120 and 140 percent.
    - Font names preview their typefaces, and each size shows a short definition in the chosen font. Large and Extra large use at least 110 and 120 percent line height.
    - Choosing a custom font adds another 20 percent to the automatic line height at every size, including its preview. Wider spacing from the source is preserved. Changes apply across books when Settings closes.
    - The selected word in the dictionary header keeps the book font.
- About shows the version, Qt major version and platform. The next line shows the short Git hash followed by the build number when available. A `*` marks uncommitted changes. Nightly builds show the number only on this line. If Kobalt loaded additional providers, About lists their IDs under Providers above Acknowledgments. Built-in providers do not appear in the list.
  - The platform line uses Kindle and PocketBook for their dedicated builds.

## Settings dialogs and formatting

- Confirmation and notice dialogs use the same patterned backdrop as settings choices.
  - Their headings have a divider above the message. Actions share a connected footer, with Cancel on the left and the primary action on the right.
  - If either label does not fit on one line, the actions become full-width stacked rows, with the primary action above Cancel. Labels can wrap with padding. Single-action notices use the full footer width.
  - Bookmark and annotation removal show the page number when available and a shortened excerpt of the saved passage.

- System > Power Savings > Hybrid engine pagination controls when Hybrid counts the whole book again after a text or layout change. It applies to all books, including cached books. The current page and page estimates update without waiting.
  - Default waits 15 seconds or until the first page turn, whichever comes first. Opening Navigate also ends this wait.
  - Battery Efficient requires both 60 seconds and three page turns. Opening Navigate does not skip either condition.
  - Quick starts counting as soon as the engine is free.
  - Opening Text or Layout pauses the wait. Applying another layout starts the wait and turn count again. Opening a book and rotating the screen keep their usual behavior.

- System > Nitpicks > Always display publisher provided page numbers is off by default. When it is on and the book has a publisher page list, Kobalt uses the print edition’s labels for book locations. It calls its own layout pages “screens” throughout that book, including before the first print marker. Without a page list, Kobalt uses “pages” regardless of the setting.
  - The current screen uses the label of its first passage. A saved or searched passage uses its own label. Percentages still follow the reading layout.

- System > Nitpicks > Reading time in status bar shows a sample of each reading time message. Session is the default. Today counts reading across all books since local midnight. Off hides the message and keeps Stats available.
- System > Nitpicks > Progress percentages offers Whole percentages (the default) and One decimal place, with examples in the choice dialog.
  - Numbers follow one rule: the interface is English, so percentages read 8.1% and counts read 12,345 words on every device. Page numbers use plain digits. When the interface is translated, numbers will follow the interface language.
  - With One decimal place, Kobalt's sleep and power-off screens show the same decimal. Kobo's own sleep screen keeps whole percentages. Closing Settings applies and saves the choice for book and chapter progress in the header, footer and their previews.
  - It does not change page counts, saved positions, Stats or sync prompts.

## Hidden features

- System > Feature Visibility > Hidden features follows System Integration.
  - It shows the hidden feature names, or None. It opens the Hidden features checklist. Recent books comes first, followed by Navigation and Stats. Activity sits under Stats. Reading menu progress hides the strip above the reading menu tabs. Next are the toolbar features KOSync, Annotations and Bookmarks, followed by Highlight links and My Words.
  - Hiding Stats also hides Activity. Showing Stats again restores the separate Activity choice. Reading history continues in either case. Each row shows the feature icon on the left and its checkbox on the right. Tapping anywhere on the row toggles the checkbox.
  - Done accepts the checklist; Cancel or tapping outside discards its changes. Accepted items are hidden when Settings closes. The remaining toolbar actions and tabs fill the available space. Navigate and Stats choices also disappear from the default menu view selector.
  - Minimal and Standard stay available under Default menu style. An incompatible default menu view resets to Minimal. Related feature options return to their defaults. Unchecking an item restores its UI.

- Hiding Highlight links removes its reading-menu button and link count. Link taps still follow the Tappable links choice, and long presses still offer Follow link. Unchecking Highlight links restores the button on pages with links.

- Bookmarks and annotations stay saved.
  - Existing highlighted text stays visible, but annotation controls are hidden. Bookmark ribbons, pins and corner taps are hidden with bookmarks. Hiding Stats also hides the elapsed-session message in the reading menu. Stats visibility does not change reading history or time estimates.
  - KOSync is different: checking it cancels active sync work and stops manual, opening, periodic, sleep, wake and closing syncs. The account is retained. On Kobo and Tolino, the device’s own sync is unaffected.

## Light

- The Light panel always includes a Dark mode checkbox on devices with frontlight support.
  - It changes the same dark-mode setting as Settings > Display > Dark mode. Hosts without Light keep the Settings entry.
  - Dark mode, Reading stats, the dense Stats chart and the page button actions apply at once and save afterwards on the profile writer thread, so no control waits or dims while it saves.
  - A failed save is rare: the change stays for the session and Settings shows that it could not be saved. On short screens, Light omits its swipe hint so the controls fit.

- Closing Light through its tab or a tap on the visible page restores the default menu view. Switching to another panel keeps that panel open. Dismissing the reading menu keeps all its panels closed until the menu opens again.

- On compatible BOOX Android firmware, the Light tab controls brightness and warmth.
  - Edge gestures use the same setting as other platforms: swipe the left edge for brightness or the right edge for warmth. Cancelled brightness drags restore the original raw level. BOOX automatic light schedules are not exposed.
  - Regional refresh requests use REGAL for light-background text turns, GU for other partial updates and GC for requested cleanup. Physical refresh quality and unchanged header/footer behavior depend on the firmware and need device validation.

- Other Android devices support screen brightness and, with a hardware-accelerated reader layer, software warmth. See [Screen brightness and warmth](android.md#screen-brightness-and-warmth).

- Below the brightness and warmth controls, the Light panel offers Automatic brightness on Kobo devices with an ambient light sensor. It uses Nickel's saved sensor setting. Moving the brightness slider or swiping the left edge turns it off and stops any brightness animation already running. Cancelling a brightness gesture restores the original level and automatic-brightness setting.
- On Kobo and Tolino devices with adjustable warmth, Follow the device’s warmth schedule uses Nickel’s saved automatic warmth setting, including when Kobalt opens for the first time. It follows the bedtime configured in the device settings. Manual warmth adjustments turn it off; checking it again resumes the schedule. Opening or closing the reader preserves the setting.
- Both options use the reader settings' checkbox and label size. A press on these options, or on Dark mode, does not fill the row gray; only the checkbox changes. They sit together in compact rows, with checkboxes on the left. A thin divider separates these options from the sliders and is hidden when neither option is supported.
- Nickel keeps its normal sleep and power behavior.
- The Light panel shows an italic edge-swipe tip with a hand icon above its controls when edge gestures are enabled. The tip sits in a light gray band across the panel, with space before the controls. The short hint fits on one line at six-inch widths.
- Devices with only brightness control get a left-edge hint.
- Layout uses Horizontal margins and Vertical margins; slider labels wrap when needed on smaller screens. Both margin controls use the unchanged 0 to 120 range, measured at 300 ppi and scaled for the screen. A drag snaps to stops of 12. The plus and minus buttons change the value in steps of 3.
- The toolbar and the panel cover the page edges. While Layout is open, a scaled copy of the whole page appears between them, with its header and footer. It sits on the same gray background as the Styling samples. A Preview caption appears beside it when there is room.
- A dashed line marks the margin that you adjust.
  - A drag only moves the slider. After the release, or after a press of plus or minus, the book is laid out again and the copy updates once.
  - It starts at the first word of the page that you were reading, so the same text stays in place at every margin. Near the end of a chapter it starts earlier, to show a full screen.
- The page that you read after you close the panel follows real page breaks, so it can start a few lines earlier.
  - The copy does not appear when the space between the toolbar and the panel is too short for a readable page, such as on a phone in landscape. A tap in its space reaches the page and closes the panel.

- The Light tab is shown when the host can control brightness.

- A vertical swipe along the left edge changes brightness.
  - On devices with adjustable warmth, a vertical swipe along the right edge changes warmth, and turns off automatic warmth like Nickel's slider does.
  - Each edge zone is 13% of the page width, as in Nickel's reader.
    - Both swipes follow the finger at a constant rate: a third of the page height changes half the light range.
    - Brightness and Android software warmth changes round to the nearest whole percentage point, with half steps rounded away from zero in both directions on Qt5 and Qt6. Hardware warmth swipes snap to 10% levels, using the nearest supported hardware step when a level is not available.
  - A popover with a three-pixel border at 300 ppi, scaled to the screen density, on every side shows the percentage and a bulb for brightness or a sun for warmth. The bulb fill follows brightness, with rays added at 30%, 50% and 80%. The warmth rays grow from dots at zero and become thicker at 80%.
  - After release, the final percentage stays visible for at least 1.5 seconds. Its removal requests one full-screen refresh to clear the frame from the page. Cancelling restores the original level and clears the frame with the same refresh.
  - Brightness and warmth swipes each require support for their respective control. To use either swipe while highlighting, first [turn off highlight mode](annotations.md#annotations).
  - Settings > Controls > Swipe along edges to adjust frontlight turns both swipes off; they are on by default. With larger interface text the switch is called Adjust light with edge swipes. Its description names only the swipes that the device supports.
  - Settings > System > Nitpicks > Controls > Disable warmth swipes turns off the right-edge swipe on its own. It is off by default. The Warmth slider and device schedule remain available where supported.
  - Settings > System > Nitpicks > Controls > Edge swipe limits sets the minimum and maximum level that one swipe reaches, for brightness and, where supported, for warmth. The row appears on devices with a frontlight and reads Off while every limit is at 0% and 100%.
    - A swipe stops at a limit unless it starts at or past that limit. With a minimum brightness of 1%, one swipe down stops at 1% so the light stays on, and a second swipe down can turn it off.
    - Each light has a two-handle slider. The handles cannot cross and stay at least 1% apart. A press moves the nearer handle, and where the handles overlap, the left half takes the lower handle. There are no minus and plus buttons because it would be unclear which handle they move.
    - Below each slider, tapping the Min or Max value opens the page keypad. Set accepts only a percentage between the other limit and the end of the range.
    - Apply keeps the new limits in Settings, which saves them when it applies its other changes. Restore defaults resets every limit to 0% and 100%. The limits do not change the Light panel.
    - A hardware warmth swipe applies the limit after its 10% levels, then uses the nearest supported hardware step, as other warmth changes do.
  - Light commands are queued ahead of pending paints and use the latest finger position. The pop-up updates after a 150 ms pause in movement, so it can follow behind the actual light level during a continuous swipe.
  - The separate Show frontlight gesture pop-up checkbox is on by default. Turn it off to keep adjusting brightness and warmth without showing or clearing the pop-up. Successful gestures still save the level, and cancellation still restores the original level and automatic setting. This choice does not disable the gestures or change platform support.
  - The Light panel changes brightness and warmth through Nickel's own settings. Moving the warmth slider turns automatic warmth off, like Nickel's slider does. Follow the device’s warmth schedule turns it back on. The device settings control bedtime.

- System > Developer contains Rendering engine.
  - Its Hybrid and More accurate choices are layout modes of Blaze. Closing Settings after a change reloads the publication at the current reading position.
  - Hybrid opens with the current part laid out and lays out the whole book while you read. To change when it repeats this work after a text or layout change, open System > Power Savings > Hybrid engine pagination.
  - More accurate lays out the whole book before it opens.
  - In Hybrid, the debug header gives the initial page estimate a small share of the percentage. Most of the range follows the work of laying out the whole book.
  - Faster, which never lays out the whole book, is offered only in debug mode. Turning debug mode off changes a Faster choice back to Hybrid, and a saved Faster opens as Hybrid. Saved bookmarks and annotations stay in the open session.

- System > Developer > Debug mode is off by default. Checking it shows the Debug tab after About at once. Closing Settings saves the choice. Debug mode also offers Justification mode in Styling, Faster in Rendering engine and the Page turn time, Chapter load time and Book status fields in the header and footer picker.

The Debug tab includes these sections.

- Caches.
  - Evict book cache removes the parsed copy and the pages of the open book. Clear all caches removes the parsed copies of all books and the preview tiles.
  - Both ask first, then close the book: the place in the book, bookmarks and annotations are saved and stay. The book is not kept in memory for a quick return. The next opening parses and lays out the book again.
  - Neither changes saved reading data or settings.
- Diagnostics.
  - Detailed diagnostics writes timings and background work to the diagnostic log. On Kobo builds without verbose diagnostics it applies at once and writes or removes `.adds/kobalt/diagnostics-enabled`, so a restart keeps the choice.
  - Builds that always write the detailed log show it checked and disabled. Clear diagnostic log shows the size of the log and its older files and removes them.
- Device. Version with the commit, the Qt version, the firmware, the processor cores online and configured, the free storage and the size of the caches. Tap a fact to read them again.
