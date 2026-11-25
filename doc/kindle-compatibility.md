# Kindle compatibility

The [experimental package](kindle-install.md) accepts the standard PW5, PW4 and the 2019 and 2022 Basic. Earlier versions were tested on a physical PW5. The launcher checks the model code before stopping stock services, and the QPA checks that the framebuffer matches the selected driver. The oldest Kindles are outside this work.

## Comparison with KOReader

This assessment uses KOReader's [device adapter](https://github.com/koreader/koreader/blob/25183e27bcb3f14f1bd7e36c23196894da2cdc2c/frontend/device/kindle/device.lua), [display adapter](https://github.com/koreader/koreader-base/blob/43c2e1c4c29f8b6caa95d1a0996cc2b55fc682ed/ffi/framebuffer_mxcfb.lua), and [Kindle ABI declarations](https://github.com/koreader/koreader-base/blob/43c2e1c4c29f8b6caa95d1a0996cc2b55fc682ed/ffi/mxcfb_kindle_h.lua), inspected on 25 November 2026. These sources identify likely work; they do not certify Kobalt's compatibility. No KOReader implementation is bundled in Kobalt.

| Device family | KOReader display path | Work needed in Kobalt |
| --- | --- | --- |
| PW5 standard | MediaTek | Implemented experimental target. Repeat runtime and physical checks for each candidate build. |
| Regular Kindle 2022 | MediaTek | Uses the same backend as PW5. Warmth is optional and swipe depends on the loaded waveform. |
| PW5 Signature, PW6, regular Kindle 2024 | MediaTek | Likely next candidates for the existing backend. Verify framebuffer ID, grayscale layout, rotation, input and power services in their own firmware. Handle absent warmth controls and separate light-sensor capabilities. Do not assume the PW5 waveform file location or swipe capability. |
| PW4, regular Kindle 2019 | Rex | Routes refreshes through the 80-byte Rex ABI and checks the framebuffer layout before mapping it. The regular Kindle 2019 has a distinct touch-release protocol and restricted night-mode behavior. |
| Oasis 2 and 3 | Zelda | Add the 88-byte Zelda update structure, buttons, orientation and model capabilities. |
| Scribe and color models | MediaTek with model-specific capabilities | Verify each model's CPU/userspace ABI and input coordinates. Add pen behavior where needed. Color support requires CFA-aware rendering and waveform handling; sending grayscale pixels through a familiar ioctl is not color support. |

## Firmware observations

Fresh headless firmware instances provided the following layouts and accepted refresh requests. These are firmware-emulator observations, not physical-device certification.

| Fixture | Framebuffer | Visible pixels | Bytes per row | Update ABI |
| --- | --- | --- | --- | --- |
| Regular Kindle 2019, 5.18.1.1.1 | `mxc_epdc_fb`, 8-bit grayscale | 600 × 800 | 608 | Rex, 80 bytes |
| PW4, 5.18.1.1.1 | `mxc_epdc_fb`, 8-bit grayscale | 1072 × 1448 | 1088 | Rex, 80 bytes |
| Regular Kindle 2022, 5.19.2 | `hwtcon_v2`, 8-bit grayscale | 1072 × 1448 | 1072 | MediaTek, 96 bytes |

Independent ARM probes submitted full GC16 updates of existing pixels and waited for completion on each fixture. Rex returned a positive value from its successful completion wait; success must not require a zero return. Both display adapters use the same stride-aware grayscale copy and serialized refresh queue. Selecting the ABI from the framebuffer name alone is insufficient because older i.MX and Zelda families can share similar identifiers.

The regular Kindle 2019 uses nominal 167 DPI and reports unknown physical dimensions. Its touch controller is `cyttsp5_mt` on `event2`. The 2022 fixture uses `goodix-ts` on `event1` and 300 DPI. Both report no warm light. The device diagnostic treats warmth as optional. Rex has no native swipe fields.

The full-system emulators ran the packaged reader on all four targets. Touch opened Type Tester, turned a page and returned through the Library's Exit Kobalt action to the stock framework. The PW5 and the 2019 Basic also produced a full-screen driver request after dismissing the reader menu. A PW5 swipe completed, but a later swipe timed out in the firmware's waveform pipeline and Kobalt exited through its display failure path. These checks do not establish repeated swipe reliability or panel behavior on hardware.

The 2019 Basic advertises packet touch even though its driver can answer an unadvertised slot query. Kobalt uses the advertised axis bitmap to choose the touch protocol. The launcher also accommodates firmware that rejects unloading an absent overlay or keeps reporting splash after accepting its unload. It waits for the screensaver module to disappear before the power bridge reports readiness.

## Stock display helper fallback

Amazon ships `eips` in both the inspected PW5 firmware 5.19.2 and [regular Kindle 2019 firmware 5.18.1.1.1](https://d1s31zyz7dcc2d.cloudfront.net/2026/5/21/dd54d98d-73d6-49c9-9871-0244bdae8596/update-J18010101-rex_jaeger-023-fwo_4769670023.bin). Both binaries describe displaying a PNG and refreshing the current framebuffer with `eips -s w=<width>,h=<height> -f`. This is a common command-line interface; the driver ioctls underneath still differ by family. The inspected PW5 executable contains its display implementation rather than depending on a separate shared display library.

The documented current-buffer operation completed with a full GC16 update in the PW5 firmware emulator, and the framebuffer checksum stayed unchanged. It also completed successfully in the regular 2019 Kindle, PW4 and regular 2022 Kindle firmware fixtures. An unsupported `--help` probe did not finish normally and was terminated; this does not establish a defect in the documented operation. Use the binary's embedded usage instead of assuming GNU-style help options.

A compatibility backend could keep a known grayscale framebuffer layout and delegate refreshes to the device's own helper. For an unhandled pixel layout, delegating PNG display would also let Amazon's code own conversion and framebuffer access, at a higher cost for encoding and process startup. Either route needs bounded execution, verified completion behavior, and serialization with Kobalt's refresh queue. A timed-out helper must not allow unsafe buffer reuse. Conservative full refreshes are a useful starting policy; animation and tuned partial updates can remain with the direct backends.

This fallback is not implemented or enabled in the ZIP. The selected implementation approach is direct driver-family backends, following KOReader's structure. Keep the helper as a possible compatibility fallback. Its successful probe does not validate ongoing rendering, error recovery or lifecycle behavior on every firmware.

## Build and service compatibility

The current SDK builds ARMv7-A/NEON hard-float binaries for glibc 2.20. KOReader distinguishes newer hard-float firmware from older soft-float targets. Supporting a recent model on current firmware does not imply support on its original firmware. Inspect the loader, ELF attributes, dependency closure and CPU instructions for every proposed firmware target. A separate SDK belongs in kobuild, not in an application-side compiler workaround.

Support parity also requires model detection, touch release and dropped-event recovery, buttons, rotation, brightness, warmth where present, battery, Wi-Fi, suspend/resume, USB export, and reliable restoration of the stock UI. Automatic brightness and pen input are separate capabilities. Kobalt already has many service adapters for PW5, but their property names and lifecycle must be checked against each firmware family.

## Validation without owning each device

Use several checks, keeping their evidence separate:

1. Verify ABI sizes, offsets and ioctl numbers against the firmware's headers and a pinned independent implementation. The current native suite compares the PW5 contract with KOReader declarations.
2. Exercise pixel bounds, stride, inversion and request sequencing with a fake framebuffer and driver. Inject submission failures, completion failures and timeouts. Never reuse pixels after an uncertain completion.
3. Audit packaged ELF files and execute the ARM reader against extracted stock libraries. The current QEMU userspace smoke covers this layer, using the offscreen Qt plugin.
4. Boot each target firmware in a full-system emulator, then test the real QPA, touch injection, sleep transitions and launcher recovery. The public [eink-emulator](https://github.com/katadelos/eink-emulator) has models for PW4, PW5 and several regular Kindles. Its device implementations still need inspection: a successful ioctl response is weaker evidence than a driver that checks payloads and completion ordering.
5. Capture equivalent refresh requests from KOReader and Kobalt in the same firmware environment. Compare geometry, flags, marker lifecycle and waits. Compare waveform policy separately, since Kobalt intentionally uses a simpler policy. The checked-in ABI fixture is not this runtime differential test.
6. Request supervised physical tests before promoting a model beyond experimental status. Check panel quality and ghosting, repeated book transitions, sleep/wake, battery drain, USB recovery and normal exit.

Full-system emulator and live KOReader trace comparisons are not part of the current automated suite. Even a full firmware boot cannot establish panel quality, waveform timing, standby power or recovery on a physical device.

## Installation parity

The ZIP contains the runtime, an extension menu, experimental instructions and build provenance. Users copy it through USB storage and start it with their installed compatible launcher. It does not require SSH, replace KOReader, install a jailbreak, or update firmware. See [installation](kindle-install.md) and [package generation](building.md#kindle).

KOReader's current [installation guide](https://github.com/koreader/koreader/wiki/Installation-on-Kindle-devices) describes package-manager installation, scriptlets, booklets and legacy launchers. Kobalt includes a Library scriptlet and an extension menu for compatible launchers. Matching those installation routes would require maintained recipes and launcher entries for each ecosystem, update and removal tests that preserve profiles, and separate artifacts where CPU or firmware ABIs differ. Do not use KOReader's package name or installation commands for Kobalt.
