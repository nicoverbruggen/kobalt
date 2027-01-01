# Book styles

## Book normalization

Settings > Styling includes Book Normalization.

- The Book Normalization row opens its own settings page. The Recommended, Full and Custom presets stay visible as you page through the rules. Remove additional wrapper margins is indented under Use Kobalt page margins. The rules are grouped under Page, Text, and Color and weight. Back returns to Styling.
  - Recommended is the default: normalize body text size, use Kobalt page margins and reduce chapter-start spacing, with opening-letter normalization, paragraph-gap removal and first-line indentation off. Full enables every rule. Changing a checkbox selects Custom. Unchecking every rule in Custom turns normalization off.
  - The rules apply to all books. A change on the page takes effect in Settings at once. Closing Settings saves and applies the choices.

- When selected, the paragraph rules give recognized ordinary paragraphs a 1.2 em first-line indent and remove their bottom gaps.
  - Text-initial normalization is independent of these paragraph rules. Recognized text initials and CSS first letters lose their enlarged size and float wherever they appear, including after a subtitle, in short paragraphs and in quotations. Characters and image-based initials stay unchanged.
  - Explicit paragraph spacing and indentation settings take precedence. The paragraph rules leave headings, quotations, verse, tables, right-aligned text, hanging indents and paragraphs with leading gaps unchanged. Short or uncertain paragraphs also keep their spacing and indentation.
  - Recognition does not cover every publisher convention.

- Kobo spans and their IDs stay intact, including in kepubify conversions. The original EPUB is never rewritten. Turning the option off restores the current Kobalt styling. Changing the mode reflows pages while retaining the source reading anchor.


- Book normalization includes independent Use Kobalt page margins and Reduce chapter-start spacing rules.
  - The first overrides HTML and body margins and padding so the Layout margins apply. The second removes margins at forced page breaks. Space above illustrations at chapter starts is preserved. If a float extends into a discarded chapter-start margin, Kobalt keeps the part of the margin the float needs. Both rules are on in Recommended and Full.
  - Turn either off in Custom to keep that publisher styling. The current book reflows without losing its reading position. Text and Layout controls still apply. CSS `@page` rules remain unsupported by the renderer.
- Remove additional wrapper margins adds to Use Kobalt page margins and works only while that rule is on. Some books set their page margins on a `div`, `section`, `article` or `main` block that holds the whole chapter, instead of on the body. When that block is the only element in the body, the rule removes its side margins and padding and allows it to fill the available width. Its top and bottom spacing stays. Kobalt cannot tell such a block from one that is indented on purpose, so the rule is off in Recommended and on in Full. A Full selection saved before the rule existed keeps it off and shows Custom.

- Normalize text colors replaces publisher text colors with pure black in light mode and pure white in dark mode. Publisher background colors become transparent so text stays readable on the theme background. Glyph edges keep antialiasing. Images keep their existing rendering and dark-mode behavior. Recommended leaves this rule off; Full enables it. The original book stays unchanged.

- Normalize light font weights brings weights below regular up to regular in any reading font, including Publisher Fonts. It also raises a selected variable weight below regular for rendering, up to the highest weight the font supports. Turning off the rule restores the saved weight. Recommended leaves it off and Full enables it. Existing settings keep the rule off until you enable it or choose Full again.

- Normalize body text size shows the book's main text at the size chosen in Text, whatever size the publisher gave it. Kobalt finds the size that most ordinary paragraph text uses, leaving out notes, lists, quotations and epigraphs, and scales the whole book so that this size matches the reading size. Headings, notes and other text keep their size relative to the body text: a heading twice the size of the body text stays twice the reading size. Fixed sizes in px or pt follow the reading size in proportion too. Nested relative sizes, such as 0.9em inside 0.9em, keep their exact proportion instead of being rounded to a pixel at each level.
  - A book needs at least 1000 non-space characters of body text, with one size for at least half of it. Otherwise, and when the body text would scale by less than half or more than double, the book keeps its own sizes.
  - Hybrid measures the opening chapter with the following chapters that fit in its usual reading window. Once the whole book is ready, Kobalt saves its measurement with your reading position. Hybrid can then reopen at that size without sampling the surrounding chapters again. The preview and font edits keep the measured size. If the whole book gives a different size, page turns keep the current layout through the window. The reader can switch when the next chapter starts on a new screen.
  - The rule is first in the list and on in Recommended and Full. Settings saved before the rule existed turn it on; a rule turned off stays off.

- Skip pages of empty space leaves out a page that would show only a margin or padding. Such a page can appear when a large margin or bottom padding does not fit at the bottom of a page and the next line does not fit after it, mostly at large text sizes or on short pages. CSS keeps the page, so the rule is off by default. Padding that a background or border paints keeps its page, and pages with text or images stay the same. Chapter mode and the whole book give the same pages either way. Recommended leaves the rule off; Full enables it. Existing settings keep the rule off until you enable it or choose Full again.

## Custom book styles

- `userstyle.css` adds your own CSS to every book. Use it for changes that the Text and Layout panels do not offer, such as paragraph indentation or heading alignment. It changes book content only, not the reader interface.

### Where the file goes

Kobalt does not create the file or ship a default. Create it as a plain text file:

| Platform | Location |
|---|---|
| Kobo | `.adds/kobalt/userdata/userstyle.css` on the Kobo drive, beside `settings.json` |
| macOS development app | `~/Library/Application Support/Kobalt/Kobalt/config/userstyle.css`, beside `reader-settings.json` |
| Android | The app-private `config/` directory. There is no in-app file picker or editor. |

- Updates keep the file. It is not part of the asset manifest, so editing or deleting it does not affect installation checks.

### When changes apply

- Kobalt reads the file each time a book opens. After an edit, close the book and open it again. A changed file also discards cached layouts that were made with other CSS. Appearance previews use the same CSS as the open book. To stop using custom CSS, delete the file or leave it empty.

### How your rules combine with the book's

Your rules go into Kobalt's base stylesheet, after Kobalt's built-in styles and Text settings. CREngine applies them in this order:

1. Ordinary rules in your file rank below the book's own styles. They apply only where the publisher sets nothing.
2. Rules marked `!important` rank above ordinary publisher styles. Use a selector that is at least as specific as the book's.
3. Some Text and Layout settings already use `!important`. Your rules for these settings need `!important` and enough specificity too.
   - Line spacing applies to each text block, including table cells and captions, so it follows that block's own text size. Floats such as drop caps use the book's line height for their own text.
   - Page margins use it while Reduce publisher spacing is on.
   - Alignment uses it when the choice is other than Publisher. Kobalt sets alignment on marked text blocks with an attribute selector. To override it, set Alignment to Publisher or use a selector such as `p[data-kobalt-prose]`. The rule `p { text-align: left !important; }` has too little specificity.
   - Hyphenation uses it when the choice is On or Off.
   - The font family uses it when you choose a reading font other than Publisher Fonts.

- When a reading font is chosen, it replaces every font except code and MathML unless your CSS sets the font itself.

### Examples

```css
/* Remove paragraph indentation. */
p { text-indent: 0 !important; }

/* Add space between paragraphs. */
p { margin-top: 0.5em !important; margin-bottom: 0.5em !important; }

/* Centre chapter headings. */
h1, h2 { text-align: center !important; }
```

### Limits

- The file must be at most 256 KiB and must not contain NUL bytes. Kobalt ignores a missing, unreadable or oversized file, and the book still opens. Rules use the CSS that CREngine supports. CREngine handles CSS syntax errors itself; they never cause an installation error. Font fallbacks stay built into the app and cannot be changed here.
