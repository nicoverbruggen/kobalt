<p align="center">
  <img src="assets/logos/kobalt-stacked-vertical-bare.svg" alt="Kobalt" width="118" height="124">
</p>

**Kobalt is an EPUB reader with a Qt reading interface. Its rendering engine is [Blaze](doc/engines.md), Kobalt’s fork of CREngine, which is optimized for low-power, single core ARM chips.**

The reader UI is its own thing, and it comes with a library organization option for platforms where integration with existing library features isn't possible. On Android, for example, it runs as a standalone app, and on Kobo and PocketBook it runs somewhat integrated into the original OS.

### Which platforms are currently supported?

- **Kobo** (the primary platform; Kobo OS 4.x and Kobo OS 6.x beta)
- **PocketBook** (universal ARM, 6.10+)
- **Android** (universal ARM, Android 9+)

Compatibility varies by model. Kobalt also works on some **Kindle** devices, but requires a jailbroken device, and software 5.12 or newer.

See the [device support list](doc/device-support.md) and [Kindle firmware table](doc/kindle-compatibility.md).

### Which platforms are for development only?

Development can be done on macOS (ARM only) or Linux (x86 only). WSL is not supported, and I have no plans to add support for it in the future as a development platform.

### Desktop development

Follow the [macOS setup guide](doc/building.md#mac) or the [Linux setup guide](doc/building.md#linux). Once the prerequisites are installed, run `./start.sh` from the repository root and choose **Build and launch desktop**. The build guide also covers building and running tests from the terminal.

## Installing and removing Kobalt

The easiest way to install Kobalt is via [the website](https://kobalt.nicoverbruggen.be). For manual installation, follow the instructions for [Kobo](doc/installation.md#manual-installation), [Android](doc/installation.md#install-on-android), [PocketBook](doc/installation.md#install-on-pocketbook) or [Kindle](doc/kindle-install.md).

> [!TIP]
> On Kobo, Android, PocketBook and Kindle, open **Settings → About → Manage updates...** to check for updates. If your build doesn't show this option, download the latest version from the website.

## Issues and contributions

This repository contains Kobalt's public source. Please use the [Discussions](https://github.com/nicoverbruggen/kobalt/discussions) tab here on GitHub to report bugs, share ideas, or ask questions. GitHub Issues are not used, and planned or in-progress work is tracked separately on the [public tracker](https://kobalt-dev.nicoverbruggen.be/tracker).

If you have a sample book that exhibits an issue, please attach it if you are permitted to do so. This helps reproduce and fix issues more quickly. You may want to consider scrambling a book's text and having its images blacked out with my [scrambler](https://kobalt-dev.nicoverbruggen.be/scramble) or a similar plugin for Calibre to avoid sharing copyrighted content. Thank you!

### Pull request policy

I do not accept pull requests on this repository, and unsolicited PRs will be closed. If you have a bug fix or feature idea, please open a thread in [Discussions](https://github.com/nicoverbruggen/kobalt/discussions) instead, or feel free to maintain your own fork (see [Publishing a fork](#publishing-a-fork) below).

## Publishing a fork

The name *Kobalt* is reserved for the original project. To avoid confusion, I ask you to give your app a different name before publishing a direct fork or another EPUB reader based on this project. If you are releasing a fork, please identify your app as a fork of Kobalt on its about screen and at the top of its README.

Include a link to [the original Kobalt repository](https://github.com/nicoverbruggen/kobalt) in the README notice, too. This way people can find their way back to the original.

## Acknowledgements

For a complete list, please check out [the acknowledgements](doc/acknowledgements.md) document.

### KOReader

[KOReader](https://koreader.rocks/) is an amazing piece of software, and some of its source is used (the renderer, for example) to make this project possible. A big thanks to the contributors of KOReader. If you feel like Kobalt is too limited in its features, you probably want to be using that instead of this.

## Disclaimers

1. This project is not affiliated with Rakuten Kobo Inc., the tolino alliance, PocketBook International SA, Amazon, or Google LLC. Kobo, tolino, PocketBook, Kindle and Android are trademarks of their respective owners.
2. The creator of Kobalt does not encourage or endorse the removal of DRM, and Kobalt does not allow for it. Kobalt only opens DRM-free books. Support your favorite author by purchasing their books.
3. This project was made with the help of agentic engineering with models from OpenAI and Anthropic. I would not have been able to make this project otherwise. Instructions intended for agents are included in [AGENTS.md](AGENTS.md).

## License

Like KOReader, this project is available under an open source license. Kobalt's own source code uses the MIT license in [LICENSE](LICENSE). Blaze and its changes to CREngine use GNU GPL v2 or later, and Qt patches use Qt's licenses. Third-party code and assets retain their own licenses and notices.

The combined package includes GPL and AGPL code and is distributed under GNU AGPL v3, without warranty. Binary releases include the corresponding source and dependency sources.
