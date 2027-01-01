# Image checks

Label `images`. Build `mac-tests`, then run `ctest --preset mac -L images` from the repository root. `ctest --preset mac -N -L images` lists its tests.

These checks cover the image viewer, image proportions, SVG limits, SVG sizes read from the root element and the image policy for resources. `desktop.imageViewer` opens the checked-in Type Tester cover in the production reader. `session.reading-book`, in [Storage and history](storage.md), checks the saved image views.

`desktop.imageViewerDithering` checks settled monochrome and colour pixels, gesture previews, zoom, Fit and unchanged controls. `engine.image-proportions` also checks mixed pages, captioned illustrations, equations, transparency and the original source used for zoom.

Run `ctest --preset mac -R '^engine.reader$'` for the bundled image decoders and drawing buffers. The GIF check draws a two-color image and compares its first and last pixels with the source colors. The palette check covers color and grayscale defaults and verifies that saving and restoring colors keeps the measured ink bounds.

For a deferred native bitmap, the reader test compares the page and image viewer with the PNG path. The provider test interrupts a pending request and checks the next draw can load the image. The session test simulates a timeout, retries the failed image and checks the loading state and final page. The cache test checks successive deadlines, duplicate taps and a second image with its own deadline. The reader gallery checks hold handling, both icons and taps across failed images of different sizes. The resource cache checks that a second decode cannot change the image.

The reader test checks reduced JPEG decoding for baseline and progressive images, including images with incomplete MCU rows. It compares smooth PNG downscaling with the full-image filter pixel for pixel for both ordinary and interlaced images with transparency.

`engine.image-proportions` includes two figures with explicit dimensions and a 95% width limit and a portrait cover that uses `object-fit: contain` in a landscape box. Set `KOBALT_TEST_IMAGE_PROPORTIONS_CAPTURE_DIR` to keep its rendered fixture pages, and run it alone with `ctest --preset mac -R '^engine.image-proportions$'`.

SVG images are rendered at their source dimensions in this prototype. These checks do not establish physical touch-driver behavior, pan refresh quality or memory use on Kobo and Android. Physical Kobo rendering and the original reported EPUB need separate validation.
