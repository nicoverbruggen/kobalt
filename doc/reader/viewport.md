# Viewport and rotation

On Kindle, open Layout in a book to choose portrait, landscape or either upside-down orientation. Kobalt remembers the choice across books. On an Oasis, changing grip still turns the Library. The book keeps the orientation selected in Layout.

On devices with automatic rotation, Layout has a lock button to the left of Portrait, Landscape and Both.

- Portrait and Landscape follow both directions of the chosen orientation.
  - If Nickel turns the screen while a book opens, Kobalt checks the screen again when it shows the reader. A locked direction takes priority. Selecting Portrait or Landscape again also corrects a screen that is on the wrong axis.
  - Both follows all four directions. Press the lock to keep the exact direction already on screen, including upside down. The padlock closes and the mode stays selected. Press the lock again to resume the mode and enable the choices.
  - Both settings apply to every book and are saved when Layout closes.

If a book opens sideways from Nickel’s library, compare the first `reader-orientation-turn` event with `reader-orientation-show` in the diagnostic log. Each turn records the screen direction before the request, the target, and the resulting direction and screen size. The show event records the rotation settings, screen direction and window size before correction. Check the next turn and `reader-resize-text` for the result. Direction values are Qt flags (1 portrait, 2 landscape, 4 inverted portrait, 8 inverted landscape). A lock value of 0 means unlocked.

## Viewport transitions

- On Kobo, Kindle, PocketBook and the desktop preview, Kobalt starts laying out the page as soon as it accepts a turn between portrait and landscape. The screen stays as it was until the new page is ready. The page and its marks then appear together in the new orientation.
  - If layout takes longer than one second, the screen turns and shows grey lines until the page is ready.
- Android controls its own rotation. Android rotation, desktop preset changes and window resizing show grey lines immediately. Text reflows after the viewport has been stable for 100 ms.
- Page gestures and page buttons are ignored until the replacement is ready so they cannot use the old page coordinates.
- If restoring the host orientation resizes the closing reader, it shows blank paper until the host takes over.

## Layout reuse when rotating

- The first switch to a new reading viewport lays out the book. Returning to the previous viewport can reuse its layout while the book and text settings stay unchanged. The source reading position stays the same across both switches. The cache uses actual dimensions and column geometry, so another window size or safe area can require layout again.

- The reader retains one alternate layout within a memory budget.
  - A text-setting change, an idle book or a layout above the budget uses normal layout on the next switch. A rotation that changes the engine’s document structure also needs normal layout. Page painting still runs for the selected viewport.
  - Layout reuse does not keep page pictures for both orientations or preload the other orientation.
  - With Hybrid rendering, the first switch to a new viewport shows the chapter and lays out the whole book in the background. The whole book keeps the layout of the previous viewport, within the same memory budget. After the reader adopts the whole book, returning to the previous viewport reuses that layout and stays in the whole book. A return before the whole book is adopted lays out the chapter, and the whole book is built again.
