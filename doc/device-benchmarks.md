# Device benchmarks

`tools/eval/devices/` keeps benchmark runs from real devices, one folder per model and one `scenarios.jsonl` per run, named after the date and the commit it ran. The files are the unchanged output of the device run. They show what each metric costs on a real device, so you can see how much faster or slower one device is than another. They are not baselines for a candidate: compare a candidate with a baseline run on the same device.

## Check reference devices

Run `cmake -P tools/eval/device-status.cmake` from the checkout you want to measure. This reads the archive and local Git history. It does not build or install anything.

The command checks `libra-2`, `clara-bw`, `libra-colour`, `pocketbook-era-lite` and `kindle`. Keep the same Kindle model for each run. The report lists missing runs separately. The historical Clara Colour results do not cover Libra Colour.

For each device, the command compares the latest usable run with committed `HEAD` once the run is more than 14 calendar days old (UTC). It recommends a rerun if either condition applies.

- At least three C or C++ files differ in the engine, rendering, reading, publication, reader window, reader storage and record writer, shared host or device host code.
- One or two of those files differ and a non-merge commit touching them mentions performance work. The check looks for a line starting with `perf:`, `perf(` or `perf `, or words such as `optimize`, `speed up`, `faster` or `reduce latency`.

Use the recommendation to plan a run. A refactor can meet the threshold and a small change can escape it. Review the diff if needed. If Git cannot confirm that the recorded commit is an ancestor of `HEAD`, check the history before comparing results.

To run a device, follow [Validate a release on devices](release-evaluation.md#validate-a-release-on-devices). Save each run as `tools/eval/devices/<device>/YYYY-MM-DD-<commit>.jsonl`. Use the measurement date and the measured commit. The check skips runs that stopped or have a failed timing, builds marked as modified and runs without completed samples for `book.open`, `page.turn` and `reflow.font-size`. A run with failed [device checks](release-evaluation.md#device-checks) stays usable for its timings, and its line then ends with `VALIDATION FAILED` and the number of failed checks. Do not take such a run as proof that the build works. Use a full run for the archive. A filtered run that includes all three scenarios can also pass this check.

## Recorded results

The table shows, for each device, the median over its runs of each scenario's median. Times are in milliseconds and memory in MiB. Every Kobo run skips `panel.footnote` and `book.open.large`, because the Kobo player can only reopen the book that is already open.

| Scenario | Clara BW, firmware 4.46.23852, Qt 5 | Clara Colour, firmware 6.0.279225, Qt 6 |
| --- | ---: | ---: |
| `book.open` | 2632 ms | 1814 ms |
| `book.close` | 819 ms | 874 ms |
| `page.turn` | 29.4 ms | 36.3 ms |
| `page.turn.chapter` | 23.0 ms | 35.0 ms |
| `panel.menu` | 394 ms | 35.3 ms |
| `panel.dictionary.long` | 308 ms | 172 ms |
| `panel.dictionary.short` | 198 ms | 119 ms |
| `reflow.font-size` | 567 ms | 605 ms |
| `memory.reading` | 200 MiB | 250 MiB |
| `memory.kobalt.reading` | 71 MiB | 86 MiB |
| `panel.settings` | 271 ms | 383 ms |
| `panel.styling.word-spacing` | 576 ms | 609 ms |
| `panel.styling.tracking` | 1207 ms | 980 ms |
| `panel.acknowledgments` | 259 ms | 396 ms |
| `panel.licence` | 493 ms | 374 ms |
| `memory.peak` | 245 MiB | 293 MiB |
| `memory.kobalt.peak` | 116 MiB | 129 MiB |

Both devices had dictionaries installed and used the default settings, with nothing else open. The Clara BW has two runs and the Clara Colour one. Between the two Clara BW runs, most medians differed by less than 5%. `panel.dictionary.short` differed by 20%, `book.close` by 13%, `page.turn` by 10% and `memory.reading` by 6%, so read those as a range. A single run gives no such range.

To add a device, follow [Device scenarios](release-evaluation.md#device-scenarios) for Kobo, [Kindle and PocketBook benchmarks](release-evaluation.md#kindle-and-pocketbook-benchmarks) or [Android benchmarks](release-evaluation.md#android-benchmarks). Copy the unchanged `scenarios.jsonl` into the device's folder and add its column to the table. Record the model and firmware with the measurements.
