# Widget keyboard checks

Label `keyboard`. Build `mac-tests`, then run `ctest --preset mac -L keyboard` from the repository root. `ctest --preset mac -N -L keyboard` lists its tests.

These checks cover the widget keyboard layouts, Shift and Caps Lock, accents, symbols, placement and lifetime. Each symbol key shows the character it types, including the ampersand. The checked symbols key shows “ABC” in light and dark themes. Desktop uses the widget keyboard. Kobo uses Nickel's keyboard through the native adapter. Android keeps its native keyboard. `component.kosync-ui`, in [KOSync](kosync.md), also types through the real widget keyboard in the account editors.

`component.text-field` checks the fields that receive the text. A field must draw every script that Kobalt has a face for with the same pixels as a label. The check also covers taps and the cursor in each script, extending and dragging a selection, double and triple taps, scrolling through 2048 characters, passwords, placeholders, composed text and the questions that Android's input methods ask. For the note editor it checks wrapping, movement by drawn row, scrolling and that typing in one row does not repaint the rows far from it. It also lets the CJK font fail to load once and checks that the field and the note show the right letters, cursor and rows after it loads.

The [Pewter keyboard checks](kobo.md#native-allocations) exercise both Kobo adapters. They cover language changes queued before dismissal: the keyboard must stay hidden and use the chosen language when explicitly reopened.

The rounded-corner checks inspect the composited keyboard, because a capture of the isolated widget fills the exposed corners with that widget's own palette.

The gallery's six-inch keyboard captures ending in `-300ppi.png` render the screen directly at 1072 × 1448 pixels with 300 PPI metadata, without the desktop frame or preview scaling. Its IBM Plex Mono and Libron captures change only the character keys for comparison. They do not change the keyboard's default font.

These headless checks exercise native Qt widgets. Physical key touch targets, touch timing, e-ink refresh and Android system-keyboard delivery need platform validation.

## Android system keyboard

`ui.androidKeyboardHandoff` keeps the same input panel rectangle while replacing one editor with another. The second editor must receive the current bounds without a rectangle change. Closing it before delivery must discard the update.

On an Android emulator with the on-screen keyboard enabled, run the [Android checks](../release-evaluation.md#android-benchmarks). Check that `check.notes` saves a note, reopens it after closing the book and cancels the edit. In `check.sync.account`, the reader must dismiss each editor, open the next one and reach sign-out without crashing.

The scenarios set the text directly. In the regular app, use the on-screen keys to enter a note and a sync server address. Check that the input and action buttons stay above the keyboard. Save the note, reopen it and cancel. Submit the address with the keyboard action and immediately open the username field. The new editor must stay visible when Android finishes hiding the previous keyboard. Dismiss the editor and check that the reader fills the screen again.

Open a note on a phone with three-button navigation. Compare the first line of the page before, during and after editing. It must stay in place when the navigation bar appears before the keyboard and disappears after it. Repeat with a text preset name. Check that the preset saves and that the reading menu closes.
