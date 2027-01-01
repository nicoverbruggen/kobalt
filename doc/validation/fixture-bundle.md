# Evaluation fixture bundle

Use a local ZIP to give both exported revisions the same Gutenberg editions. Run the commands from the repository root with CMake 3.22 or later, Info-ZIP `zip` and `unzip`, and `touch`.

## Create a local ZIP

Put the four unchanged EPUBs in one directory under the filenames in [the gallery references](../../tests/fixtures/screenshot-books.json). Choose a new ZIP path.

```sh
cmake -DCREATE=ON -DBOOKS="$PWD/build/oversight/fixture-review" \
  -DBUNDLE="$PWD/build/oversight/fixtures-v1.zip" -P tools/eval/fixtures.cmake
```

Replace `-DBOOKS=…` with `-DFETCH=ON` to download from the Gutenberg URLs in `archived_from`. Gutenberg regenerates EPUBs. A changed file fails verification. Review its ZIP integrity, EPUB metadata, text, attribution and rights before updating [the evaluation pins](../../tools/eval/fixture-pins.json). Keep the gallery pins separate.

The ZIP contains the original EPUBs and a schema 1 `manifest.json`. Its `books` object records each filename, source page, download URL, title, author, translators where applicable, rights, byte count and SHA-256. Creation fixes entry order, timestamps and permissions and stores entries without compression. The adjacent `.zip.sha256` records the checksum of the entire ZIP. Keep that value separately for verification.

## Import and evaluate

Use a trusted whole-file checksum. The importer accepts an absolute local path or an HTTPS URL and requires an empty or absent destination.

```sh
zip="$PWD/build/oversight/fixtures-v1.zip"
hash=$(cut -d ' ' -f1 "$zip.sha256")
cmake -DBUNDLE="$zip" -DSHA256="$hash" -DOUTPUT="$PWD/build/oversight/imported" \
  -P tools/eval/fixtures.cmake
```

The importer verifies the ZIP, entry list, manifest and each book against the reviewed pins. It writes the EPUBs and `screenshot-books.json` together. For an evaluation, pass `--fixture-bundle "$zip" --fixture-sha256 "$hash"` to the [evaluation workflow](../release-evaluation.md). It performs its own import.

Each revision uses `build/eval/<commit12>-f<zip12>/src`. Only these exports receive the replacement gallery references, cached EPUBs and corresponding scenario checksums and byte counts where present. Reuse verifies the full ZIP identity in the export marker, the references, the books and the scenario pins. Worktree subjects reject overrides.

Run `cmake -P tests/build/eval_fixtures.cmake` for the offline round trip and rejection checks.
