# Viewport and rotation

On Kindle, open Layout in a book to choose portrait, landscape or either upside-down orientation. Kobalt remembers the choice across books. On an Oasis, changing grip still turns the Library. The book keeps the orientation selected in Layout.

On devices with automatic rotation, Layout has a lock button to the left of Portrait, Landscape and Both.

- Portrait and Landscape follow both directions of the chosen orientation.
  - Both follows all four directions. Press the lock to keep the exact direction already on screen, including upside down. The padlock closes and the mode stays selected. Press the lock again to resume the mode and enable the choices.
  - Both settings apply to every book and are saved when Layout closes.

## Viewport transitions

- Rotation, desktop preset changes and window resizing immediately replace the page text with grey placeholder blocks at half the current font height.
  - The blocks use a subdued grey in both themes. When the transition starts, the reader asks the engine thread for the start of the text on the displayed page. A page turn does not read that text.
  - The transition repeats the sample as word segments, with widths estimated from Unicode character counts and the current text size. Line spacing, margins and destination columns follow the current settings.
  - The sample normally arrives before the first placeholder paint, because the reader asks for it before it lays out its own controls. Until the sample is ready, and when the engine is busy at that moment, the transition uses continuous placeholder lines.
  - They do not predict publisher styling or the final line breaks. Text reflows after the viewport has been stable for 100 ms. The replacement page and its marks appear together.
  - Page gestures and page buttons are ignored until the replacement is ready so they cannot use the old page coordinates.

## Layout reuse when rotating

- The first switch to a new reading viewport lays out the book. Returning to the previous viewport can reuse its layout while the book and text settings stay unchanged. The source reading position stays the same across both switches. The cache uses actual dimensions and column geometry, so another window size or safe area can require layout again.

- The reader retains one alternate layout within a memory budget.
  - A text-setting change, an idle book or a layout above the budget uses normal layout on the next switch. A rotation that changes the engine’s document structure also needs normal layout. Page painting still runs for the selected viewport.
  - Layout reuse does not keep page pictures for both orientations or preload the other orientation.
  - With Hybrid rendering, the first switch to a new viewport shows the chapter and lays out the whole book in the background. The whole book keeps the layout of the previous viewport, within the same memory budget. After the reader adopts the whole book, returning to the previous viewport reuses that layout and stays in the whole book. A return before the whole book is adopted lays out the chapter, and the whole book is built again.
