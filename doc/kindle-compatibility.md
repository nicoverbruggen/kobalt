# Kindle compatibility

The [experimental package](kindle-install.md) checks the model code, ARM loader, framebuffer layout and multitouch capabilities before it stops stock services. The same framebuffer and touch checks run again when Kobalt takes ownership.

## Experimentally supported devices

- Kindle Basic (2019, 2022 and 2024)
- Kindle Paperwhite 2 (6th generation), firmware 5.12.2.2
- Kindle Paperwhite 3 (7th generation), firmware 5.16.2.1.1
- Kindle Paperwhite 4 (10th generation)
- Kindle Paperwhite 5 (11th generation), including Signature Edition
- Kindle Paperwhite 6 (12th generation), including Signature Edition
- Kindle Oasis 2 (9th generation), firmware 5.16.2.1.1
- Kindle Oasis 3 (10th generation)
- Kindle Scribe (2022 and 2024)
- Kindle Scribe 3 and Kindle Scribe Colorsoft (finger-touch reading)
- Kindle Colorsoft (first generation), standard and Signature Edition

## Firmware observations

The KOReader device table identifies model codes, controller families and input capabilities. Its display code and pinned ABI declarations identify the refresh calls. Firmware probes identify the runtime and devices Kobalt can actually open. [KOReader model table](https://github.com/koreader/koreader/blob/25183e27bcb3f14f1bd7e36c23196894da2cdc2c/frontend/device/kindle/device.lua), [display adapter](https://github.com/koreader/koreader-base/blob/43c2e1c4c29f8b6caa95d1a0996cc2b55fc682ed/ffi/framebuffer_mxcfb.lua), [ABI declarations](https://github.com/koreader/koreader-base/blob/43c2e1c4c29f8b6caa95d1a0996cc2b55fc682ed/ffi/mxcfb_kindle_h.lua).

The Colorsoft fork uses the same ARM hard-float SDK with a separate package and verified 5.20.1 runtime. Its framebuffer check accounts for RGBX and BGRX. It also reports a white screen after a stop-mode exit and uses a pause-and-resume launcher. The fork's Colorsoft and PW3 reports apply to that code and package. [Pinned Colorsoft fork](https://github.com/bmoraida/kobalt/tree/f61c0d5e1706032579c3c0e9174672432e53beae).

Fresh headless firmware instances provided the following layouts and accepted refresh requests. These are firmware-emulator observations, not physical-device certification.

| Fixture | Framebuffer | Visible pixels | Bytes per row | Update ABI |
| --- | --- | --- | --- | --- |
| Regular Kindle 2019, 5.18.1.1.1 | `mxc_epdc_fb`, 8-bit grayscale | 600 × 800 | 608 | Rex, 80 bytes |
| PW4, 5.18.1.1.1 | `mxc_epdc_fb`, 8-bit grayscale | 1072 × 1448 | 1088 | Rex, 80 bytes |
| Regular Kindle 2022, 5.19.2 | `hwtcon_v2`, 8-bit grayscale | 1072 × 1448 | 1072 | MediaTek, 96 bytes |

Independent ARM probes submitted full GC16 updates of existing pixels and waited for completion on each fixture. Rex returned a positive value from its successful completion wait; success must not require a zero return. Both display adapters use the same stride-aware grayscale copy and serialized refresh queue. Selecting the ABI from the framebuffer name alone is insufficient because older i.MX and Zelda families can share similar identifiers.

The following stock firmware probes were made in headless full-system emulators. The model code is the one reported by that guest.

| Model code and firmware | Runtime | Visible framebuffer and stride | Input and lights |
| --- | --- | --- | --- |
| `1LG`, PW5 5.19.2 | ARM hard-float, glibc 2.20 | `hwtcon_v2` 1236 × 1648, gray8, 1248 bytes | Goodix slots, brightness and warmth. The emulator uses a Signature serial on its standard board. A Signature ambient-light reading requires real hardware. |
| `3KM`, Basic 2024 5.18.5.0.1 | ARM hard-float, glibc 2.35 | `hwtcon_v2` 1072 × 1448, gray8, 1072 bytes | Goodix slots, brightness, no warmth property. |
| `3J5`, PW6 5.20.1 | ARM hard-float, glibc 2.35 | `hwtcon_v2` 1272 × 1696, gray8, 1272 bytes | FocalTech slots, brightness and warmth. |
| `227`, Scribe 1 5.20.2 | ARM hard-float, glibc 2.35 | `hwtcon_v2` 1860 × 2480, gray8, 1872 bytes | Goodix slots; separate Wacom and stylus devices advertise pressure. |
| `3V0`, Scribe 2024 5.20.2 | ARM hard-float, glibc 2.35 | `hwtcon_v2` 1860 × 2480, gray8, 1872 bytes | Goodix slots, separate Wacom and stylus input, brightness and warmth. |
| `3H9`, Colorsoft 5.20.2 | ARM hard-float, glibc 2.35 | `hwtcon_v2` 1272 × 1696, RGBX, 5088 bytes | FocalTech slots, brightness and warmth. The emulator bypasses the panel's CFA stage. |
| `0WL`, Oasis 3 5.18.2.1.1 | ARM hard-float, glibc 2.20 | `mxc_epdc_fb` 1264 × 1680, gray8, 1280 bytes | Cypress slots advertised as 0–255, two GPIO page buttons, `bma_interrupt` orientation, brightness and warmth. |
| `D4`, PW2 5.12.2.2 | ARM soft-float, glibc 2.20 | `mxc_epdc_fb` 758 × 1024, gray8, 768 bytes | Cypress `cyttsp4_mt` on `/dev/input/event1`. |
| `0G1`, PW3 5.16.2.1.1 | ARM soft-float, glibc 2.20 | `mxc_epdc_fb` 1072 × 1448, gray8, 1088 bytes | Cypress `cyttsp4_mt` advertises 11 slots but rejects `EVIOCGMTSLOTS` with `EINVAL`. Kobalt waits for both coordinates before sending a press. A 72-byte Wario GC16 request completed. |
| `0SA`, Oasis 2 5.16.2.1.1 | ARM soft-float, glibc 2.20 | `mxc_epdc_fb` 1264 × 1680, gray8, 1280 bytes | Cypress `cyttsp5_mt` supports snapshots of all 256 slots. GPIO buttons and `bma_interrupt` report page and grip events. An 88-byte Zelda GC16 request completed. |
| `4PG`, Scribe 3 5.20.2 | 32-bit ARM hard-float userspace on a 64-bit kernel | `hwtcon` 1986 × 2648, gray8, 2000 bytes | Finger touch and a separate Wacom digitizer. |
| `4VX`, Scribe Colorsoft 5.20.2 | 32-bit ARM hard-float userspace on a 64-bit kernel | `hwtcon` 1986 × 2648, RGBX, 8000 bytes | Finger touch and a separate Wacom digitizer. |

Amazon's Basic 2024 and PW6 headers both compile to a 96-byte MediaTek update, send ioctl `0x4060462e` and wait ioctl `0xc008462f`. The two stock drivers expose slot-based finger touch in the fixtures. [Basic 2024 source for 5.18.5.0.1](https://fireos-eink-src.s3.amazonaws.com/NQtSLjKKxZu9BkaupYoTVPBr1x/Kindle_src_5.18.5.0.1_4556790001.tar.gz), [PW6 source for 5.20.1](https://fireos-eink-src.s3.amazonaws.com/TSzz83PPBmmHdHBEu4bfJV056M/Kindle_src_5.20.1_4893900050.tar.gz).

Amazon's Oasis 3 kernel UAPI confirms the 88-byte Zelda request, submit ioctl `0x4058462e` and wait ioctl `0xc008462f`. The driver returns a positive value on a completed wait, zero when the marker has already cleared, and `ETIMEDOUT` on a timed-out wait. A probe compiled against that header refreshed the existing guest pixels and got a positive completion for its marker. The same kernel identifies `bma_interrupt` and the portrait event values 15 and 16. The emulator's accelerometer is stationary. [Amazon Oasis 3 source for 5.18.2.1.1](https://fireos-eink-src.s3.amazonaws.com/Ufx0vlhzz9Dr1yS2EZAP4ZkhiS/Kindle_src_5.18.2.1.1_4821110015.tar.gz).

The regular Kindle 2019 uses nominal 167 DPI and reports unknown physical dimensions. Its touch controller is `cyttsp5_mt` on `event2`. The 2022 fixture uses `goodix-ts` on `event1` and 300 DPI. Both report no warm light. The device diagnostic treats warmth as optional. Rex has no native swipe fields.

Earlier full-system emulators ran the packaged reader on PW5, PW4 and the 2019 and 2022 Basic. Touch opened Type Tester, turned a page and returned through the Library's Exit Kobalt action to the stock framework. The PW5 and the 2019 Basic also produced a full-screen driver request after dismissing the reader menu. A PW5 swipe completed, but a later swipe timed out in the firmware's waveform pipeline and Kobalt exited through its display failure path. On a second PW5 run, AUTO timed out on the second turn and GLR16 timed out on the first. Kobalt disables animation with that specific synthetic PW5 waveform. With that guard, ZIP `f13d98de` completed two forward turns and one backward turn on the PW5 guest and returned to Home. Retail PW5 TL waveforms remain eligible. Repeated turns and panel quality still need a physical check.

The 2019 Basic advertises packet touch even though its driver can answer an unadvertised slot query. Kobalt uses the advertised axis bitmap to choose the touch protocol. The launcher also accommodates firmware that rejects unloading an absent overlay or keeps reporting splash after accepting its unload. It waits for the screensaver module to disappear before the power bridge reports readiness.

## Experimental package validation

The builds below identify themselves as `v1.0-beta.12`, based on `1cfcf0bd` with local changes. Each guest verified its ZIP checksum before extraction. The full-system fixtures used eink-emulator `a991abe` and QEMU `8e2b371d`. The test guests initially mounted USB storage with `noexec`. The launcher refused to stop stock services until execution was enabled in the guests.

| ZIP SHA-256 prefix | Model code | Emulator result |
| --- | --- | --- |
| `2c511e4a` | `1LG`, `3KM`, `3J5`, `227` | Opened Type Tester, turned a page by touch and used normal Exit Kobalt. The `1LG` and `227` identities were set on the emulator's matching boards. |
| `e5b84791` | `1LG`, `3KM`, `227`, `3V0` | Verified launch and framework restoration again. On the Scribe 2024 guest, the `3V0` identity was set on its matching board, and finger input opened and turned a page. |
| `2c511e4a`, `e5b84791` | `3H9` | Opened Type Tester and turned a page in grayscale. During the second return to stock UI, the guest kernel panicked in a `dbus-daemon` poll path and rebooted. This identifies the observed failure site. Its cause and physical-device behavior remain open. |
| `e5b84791` | `0WL` | A deliberate Qt platform initialization failure exited with status 134. The supervisor restored the screensaver, and Kindle Home returned. |
| `bde7ffca` | `0WL` | Launched from the stock Library through KUAL. The stock scriptlet also launched from a shell while Home was running. Opened an EPUB, turned forward and back with both GPIO buttons in each portrait grip, used touch in both grips, slept and woke through powerd, and returned to stock. The flipped grip came from an injected `bma_interrupt` event because the QEMU accelerometer stays stationary. Changed brightness and warmth through Kobalt and verified both values through powerd. |
| `bde7ffca` | `33X` | Set model code `33X` on the PW6 emulator and ran 5.20.1. Opened Type Tester, displayed the sleep cover, woke and returned to the stock framework. The cover used the 600 × 851 source from the fixture, and the 1272 × 1696 sleep refresh completed. |
| `a8eb5a39` | `3H9` | The color EPUB rendered exact RGB stripes. A touch advanced the page from 6% to 13%. After releasing the emulator’s sleep inhibit, stock powerd entered screenSaver and active, and Kobalt received both events and restored the page. Exit Kobalt returned status 0 and resumed the window manager. Starting KPP by app ID from the supervisor produced a stock application error. |
| `1332cda9` | `3H9` | Measured the original red, green and blue values on the emulated display, advanced by touch, displayed the sleep screen at 13%, and woke on the same page. Started the shipped scriptlet from a shell with stock Home in front. Used Exit Kobalt and forced a separate Qt display initialization failure (exit 134). The stock Home screen returned, the same KPP and window-manager processes remained alive, the boot ID stayed the same, and a touch opened the stock Library. That guest lacked the stock Library scriptlet handler. |
| `66f08466` | `3H9` | On 5.20.2 with the emulator’s scriptlet add-on (jb.sh 2.2.1, SH_Integration 4.1.0), tapped Kobalt in the stock Library. The handler opened the shipped `documents/Kobalt.sh`. Opened Type Tester, turned from the title page to “The Firm”, closed the book and tapped Exit Kobalt. Stock Home returned. Touch reopened the stock Library and returned to Home. Kobalt exited with status 0. The boot ID and the stock Home and window manager process IDs stayed the same. |

The earlier gated ZIP had SHA-256 `7b87f2520918b0dfb0ecd4bb8643229442bbfbad24023522e9802fd0d8a9ac09`. The reader, QPA plugin, diagnostic and power bridge hashes match those exercised with the `bde7ffca` build. With that ZIP installed on the Colorsoft fixture, the launcher refused the model while the stock framework stayed up. That ZIP passed the ELF dependency audit and the ARM userspace reading test against stock PW5 5.19.2 libraries.

The earlier recovery-test ZIP has SHA-256 `1332cda93e13472e89dfc654cda363b355f87bd7b7bca58c4937daabf8c1ae00`. It passed the ARM hard-float ELF audit, the stock PW5 library smoke test and the native Kindle suite. Every member matched a fresh build at that point. On stock Colorsoft firmware, the first Type Tester smoke run restored the saved position but reported different page pixels on reopen. Three further runs of the exact ZIP with fresh profiles restored the same pixels and returned to Home. An instrumented build also passed five times. The intermittent mismatch remains unexplained.

The first Colorsoft uses GCC16 for a full update containing color and GLRC16 when a smaller update paints or clears color. The driver needs an explicit color waveform. The emulator verifies the input RGB values and the update path. Panel appearance and ghosting require hardware. [KOReader’s MediaTek refresh implementation](https://github.com/koreader/koreader-base/blob/43c2e1c4c29f8b6caa95d1a0996cc2b55fc682ed/ffi/framebuffer_mxcfb.lua).

The tile test used ZIP SHA-256 `66f08466e3ac47ba48d787821eaf82025fc2c9fd5592e0a4416a9c974e48eb48`. It passed the native Kindle tests and the package verifier. When the scriptlet launcher still owns the foreground, the Colorsoft supervisor requests the stock KPP Home view. The legacy Home booklet sent the unregistered guest into device setup.

For the Colorsoft Home checks, the emulator needed the original Amazon `framework.conf` permission repair. The emulator omits it, leaving the stock Home process unable to open its own database. This fixture change is separate from the Kobalt ZIP.

The Colorsoft launcher pauses the stock window manager and keeps the framework running. Its power bridge uses a separate LIPC name. The original bridge failed at startup with error 17 because the live framework owned `com.lab126.kaf`. On 5.20.2, ZIP `e76a12e4` rendered the test EPUB’s red, green and blue stripes with the original RGB values in the emulator. Its panel preview bypasses the physical color filter. A separate boot reproduced the earlier guest kernel panic during stock setup before Kobalt had launched. The underlying kernel or emulator defect remains undiagnosed.

The build still needs supervised physical checks for the new families. Check physical Oasis grip startup, sleep and recovery, PW6 Signature light differences, Scribe pen and rotation, and Colorsoft CFA and stock UI recovery. The older ARM and keyboard-only families need their own firmware and input work. The non-touch Kindle 4 emulator (Tequila) requires a matching bootloader (`u-boot.bin`), kernel (`uImage`) and filesystem (`rootfs.img`). Kobalt currently requires multitouch during preflight. This port also needs navigation through the Library, reader and exit menu using only the device keys.

On firmware 5.20.2, a first-generation Colorsoft emulator (`3H2`) opened Kobalt from the stock Library tile, opened Type Tester, turned pages and returned to Home by touch. The ZIP was built from `f8dd7b84` with local changes (SHA-256 prefix `0974a1e0`). The emulator used a synthetic waveform.

The Scribe 3 and Scribe Colorsoft 5.20.2.0.1 kernel headers define the same 96-byte request and eight-byte completion marker as the older MediaTek interface. These models expose the controller as `hwtcon`. The V5 and first-generation Colorsoft drivers accept TL, JB and TEST waveform versions for swipes. Both Scribe guests opened an EPUB and turned pages by touch on 5.20.2 (ZIP `cc62e401`). With native animation enabled in test ZIP `afa956a5`, both guest kernels panicked in the display pipeline with an invalid LUT ID. These guests loaded synthetic V50 waveforms. Kobalt keeps native swipes disabled on both V5 Scribes. With this guard, both emulators opened Type Tester, turned a page by touch and returned to stock Home after normal exit (ZIP `d13a3ba7`, based on `f8dd7b84` with local changes). [Amazon Kindle source archives](https://fireos-eink-src.s3.amazonaws.com/sOWZpneAqEhkBzj4AMF7W8OvtS/index.html)

The PW2 test used a build from `f830bcbf` with the PW2 changes. On model `D4` with firmware 5.12.2.2, the packaged launcher selected the soft-float runtime and 212 dpi Wario profile. Touch opened Type Tester, advanced from its cover to the title page, rotated the reader to landscape and returned to the upright Library. Exit Kobalt returned status 0 and restored Kindle Home. Reopening the book restored the title page in landscape. The stock power service entered screenSaver and returned to active. Kobalt showed the sleep cover and restored the page on wake. The emulator mounted USB storage with `noexec`, so the test ran the launcher from a separate executable test volume and kept the EPUB on USB storage. Launch from a stock Library tile and physical-device behavior remain unverified.

The soft-float ZIP built from `f8dd7b84` with local changes passed its 25-object ELF audit and the EPUB save-and-reopen test against stock PW3 libraries. On PW3 (`0G1`, firmware 5.16.2.1.1), ZIP `aae9f2b2` opened Type Tester, turned forward and back by touch, slept and woke. The final ZIP (`97614fdc`) opened the EPUB and returned to stock Home. A second launch with an invalid touch device exited before stopping the framework. Its process ID stayed the same.

On Oasis 2 (`0SA`, firmware 5.16.2.1.1), ZIP `97614fdc` opened Type Tester by touch. Both page buttons turned pages in each portrait grip. The opposite grip used an injected `bma_interrupt` event. Finger touch also turned a page in that grip. Stock powerd entered screenSaver and returned to active. Both older guests launched the packaged launcher from a shell on executable test storage. The initial Oasis fixture stalled during extraction. The clean firmware fixture and a second guest completed the reading test and returned to stock Home after normal exit.

The universal ZIP (SHA-256 `3287382d480d9dff05c8acfd8cf67204363a8b25b38b70147078287cb2bda55c`, based on `f8dd7b84` with local changes) passed the package audit against both stock runtimes. PW3 (`0G1`, 5.16.2.1.1) and PW5 (`1PX`, 5.19.2) verified that same ZIP before extraction. Starting the packaged Library scriptlet from a shell selected `kindle-softfp` and `kindle-armhf` respectively. The running process and its mapped Qt libraries and display plugin came from the selected directory. Both emulators opened Type Tester, turned forward and back by touch and returned to stock Home with exit status 0. PW3 used an existing reading profile and PW5 used a fresh one.

ZIP `c8aa6e1d664aa77f9984777925ffc0d4d8292d66c5226c27ec7bc7c3b1d9b64c` from `c4844925` passed the ARM object and power-bridge checks for both ABIs. The packaged reader opened an EPUB, changed page pixels and restored the saved page on reopening against the stock PW5 and PW3 libraries in QEMU userspace.

A second test used the same ZIP on fresh PW3 and PW5 emulators with shell integration installed. On both, tapping the Kobalt tile in the stock Library opened Kobalt with the expected runtime. Tapping the Type Tester EPUB opened its cover. A page tap advanced to the title page. Selecting Exit Kobalt returned to stock Kindle Home on both devices with exit status 0.

The same universal ZIP ran on the Scribe Colorsoft emulator (`4VX`, 5.20.2). The test started the packaged launcher from a shell and opened the color test EPUB by touch. The captured page preserved all three source colors (`#E01030`, `#10C040` and `#2040E0`). A forward tap opened the text page. A backward tap restored each stripe with the same pixel count. Exit Kobalt returned to stock Home with status 0. This check covers the emulated display. Panel appearance and ghosting still require a physical Scribe Colorsoft.

On a fresh `4VX` emulator with the same firmware and ZIP, the stock Library showed no Kobalt tile. The jb.sh 2.2.1 fixture deferred scriptlet registration to its system patch stage, then skipped that stage on this rootless configuration. The packaged scriptlet and color EPUB were present. Launching from the stock Library remains unverified on this model.

## Stock display helper fallback

Amazon ships `eips` in both the inspected PW5 firmware 5.19.2 and [regular Kindle 2019 firmware 5.18.1.1.1](https://d1s31zyz7dcc2d.cloudfront.net/2026/5/21/dd54d98d-73d6-49c9-9871-0244bdae8596/update-J18010101-rex_jaeger-023-fwo_4769670023.bin). Both binaries describe displaying a PNG and refreshing the current framebuffer with `eips -s w=<width>,h=<height> -f`. This is a common command-line interface; the driver ioctls underneath still differ by family. The inspected PW5 executable contains its display implementation rather than depending on a separate shared display library.

The documented current-buffer operation completed with a full GC16 update in the PW5 firmware emulator, and the framebuffer checksum stayed unchanged. It also completed successfully in the regular 2019 Kindle, PW4 and regular 2022 Kindle firmware fixtures. An unsupported `--help` probe did not finish normally and was terminated; this does not establish a defect in the documented operation. Use the binary's embedded usage instead of assuming GNU-style help options.

A compatibility backend could keep a known grayscale framebuffer layout and delegate refreshes to the device's own helper. For an unhandled pixel layout, delegating PNG display would also let Amazon's code own conversion and framebuffer access, at a higher cost for encoding and process startup. Either route needs bounded execution, verified completion behavior, and serialization with Kobalt's refresh queue. A timed-out helper must not allow unsafe buffer reuse. Conservative full refreshes are a useful starting policy; animation and tuned partial updates can remain with the direct backends.

This fallback is not implemented or enabled in the ZIP. The selected implementation approach is direct driver-family backends, following KOReader's structure. Keep the helper as a possible compatibility fallback. Its successful probe does not validate ongoing rendering, error recovery or lifecycle behavior on every firmware.

## Build and service compatibility

The default SDK builds ARMv7-A/NEON hard-float binaries for glibc 2.20. The soft-float SDK from the same pinned kobuild release uses the ARM base calling convention for Paperwhite 2, Paperwhite 3 and Oasis 2. Both can use floating-point instructions. The package supplies Qt 6.8, zlib, OpenSSL and the GCC runtime. The firmware provides the loader and system C libraries. The hard-float runtime uses `/lib/ld-linux-armhf.so.3`. The soft-float runtime uses `/lib/ld-linux.so.3`. The power bridge loads the stock LIPC library at runtime. KOReader distinguishes newer hard-float firmware from older soft-float targets. Supporting a recent model on current firmware does not imply support on its original firmware. Inspect the loader, ELF attributes, dependency closure and CPU instructions for every proposed firmware target. A separate SDK belongs in kobuild, not in an application-side compiler workaround.

Support parity also requires model detection, touch release and dropped-event recovery, buttons, rotation, brightness, warmth where present, battery, Wi-Fi, suspend/resume, USB export, and reliable restoration of the stock UI. Automatic brightness and pen input are separate capabilities. Kobalt already has many service adapters for PW5, but their property names and lifecycle must be checked against each firmware family.

## Validation without owning each device

Use several checks, keeping their evidence separate:

1. Verify ABI sizes, offsets and ioctl numbers against the firmware's headers and a pinned independent implementation. The native suite compares MediaTek and Zelda contracts with KOReader declarations.
2. Exercise pixel bounds, stride, inversion and request sequencing with a fake framebuffer and driver. Inject submission failures, completion failures and timeouts. Never reuse pixels after an uncertain completion.
3. Audit packaged ELF files and execute the ARM reader against extracted stock libraries. The current QEMU userspace smoke covers this layer, using the offscreen Qt plugin.
4. Boot each target firmware in a full-system emulator, then test the real QPA, touch injection, sleep transitions and launcher recovery. The public [eink-emulator](https://github.com/katadelos/eink-emulator) has models for PW4, PW5 and several regular Kindles. Its device implementations still need inspection: a successful ioctl response is weaker evidence than a driver that checks payloads and completion ordering.
5. Capture equivalent refresh requests from KOReader and Kobalt in the same firmware environment. Compare geometry, flags, marker lifecycle and waits. Compare waveform policy separately, since Kobalt intentionally uses a simpler policy. The checked-in ABI fixture is not this runtime differential test.
6. Request supervised physical tests before promoting a model beyond experimental status. Check panel quality and ghosting, repeated book transitions, sleep/wake, battery drain, USB recovery and normal exit.

Full-system emulator and live KOReader trace comparisons are not part of the current automated suite. Even a full firmware boot cannot establish panel quality, waveform timing, standby power or recovery on a physical device.

## Installation parity

The ZIP contains both runtimes, an extension menu, experimental instructions and build provenance. Users copy it through USB storage and start it with their installed compatible launcher. It does not require SSH, replace KOReader, install a jailbreak, or update firmware. See [installation](kindle-install.md) and [package generation](building.md#kindle).

KOReader's current [installation guide](https://github.com/koreader/koreader/wiki/Installation-on-Kindle-devices) describes package-manager installation, scriptlets, booklets and legacy launchers. Kobalt includes a Library scriptlet and an extension menu for compatible launchers. Matching those installation routes would require maintained recipes and launcher entries for each ecosystem, and update and removal tests that preserve profiles. Do not use KOReader's package name or installation commands for Kobalt.
