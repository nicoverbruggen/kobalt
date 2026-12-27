# Editing control icons

Open an SVG here, edit the path, save it and build Kobalt as usual. The build regenerates the vector data and recompiles the icon renderer. The device uses Qt paths and the existing icon cache. No asset conversion command or new build tool is needed.

| Folder | Artwork |
| --- | --- |
| [kobalt](kobalt/) | Custom controls such as [More](kobalt/more.svg), [My Words](kobalt/my-words.svg), [Add](kobalt/words-add.svg) and [Saved](kobalt/words-saved.svg) |
| [phosphor](phosphor/) | Phosphor artwork normalized to Kobalt’s existing rendered outlines |
| [indicators](indicators/) | Device bezels and the charging bolt. The renderer rotates the bezel, sizes the battery body and draws its live fill. |

## Saving an SVG

Use [My Words](kobalt/my-words.svg) as a stroke template or [More](kobalt/more.svg) as a fill template. The build accepts a small SVG subset. For an editor that adds metadata or changes paint styles, copy the exported path data into the existing template. Keep the original viewBox to preserve icon sizing and alignment.

```svg
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">
  <path fill="currentColor" fill-rule="evenodd" d="M3 3 L21 3 L12 21 Z"/>
</svg>
```

- Keep the square root element as shown. Use one self-closing path with double-quoted attributes. Combine subpaths with additional moves. Flatten transforms before exporting.
- Use explicit absolute moves (`M`), lines (`L`), quadratic curves (`Q`), cubic curves (`C`) and closes (`Z`). Separate decimal coordinates with spaces or commas. Convert arcs to curves and expand shorthand commands.
- Use `fill="currentColor"` with a `nonzero` or `evenodd` fill rule. For strokes, use `fill="none"`, `stroke="currentColor"`, a positive stroke width and round caps and joins. The renderer supplies the colour. Use holes for transparent details.
- Use filled silhouettes on a shared 256-unit canvas for Wi-Fi levels. Keep the charging bolt a filled silhouette. Its contrasting outline is drawn by the battery indicator.
- Run `ctest --preset mac -R '^(build.icons|component.ui)$'` after building the tests on macOS. Invalid artwork reports its filename during the build.

## Adding an icon

Place a lowercase, hyphenated SVG here or one folder below. The [compiler](../../cmake/icons.cmake) converts slashes and hyphens to underscores. For example, `kobalt/my-words.svg` becomes `artwork::kobalt_my_words()`. Map the control to its function in [icons.cpp](../../src/ui/controls/icons.cpp). See [Control icons](../../doc/building.md#control-icons) for adding a feature ID.

## Sources

The [Phosphor manifest](phosphor/manifest.json) records the source revision and upstream checksums. The active files preserve the curves and coordinates used by the reader. The originals in [upstream](phosphor/upstream/) are references and are excluded from the build. The chapter arrows, hardware buttons, zoom, lock and bookmark variants also derive from Phosphor artwork. See the [MIT notice](../notices/Phosphor-MIT).

[Bold reading](bold-reading.svg) and its [square variant](kobalt/bold-square.svg) use IBM Plex Sans outlines. The [Wikipedia search icon](kobalt/wikipedia-search.svg) uses the Wikipedia W favicon from Wikimedia Commons. See [acknowledgements](../../doc/acknowledgements.md).
