# Build and flash

<!-- include "README.md:build" -->
*How to build, flash and test is in the [README](../README.md#build-flash-test).*
<!-- /include -->

## Notes

- Always pass `-e` when uploading. A bare `pio run -t upload` builds both
  environments and tries to flash each to whatever board is connected.
- The platform is pinned in `platformio.ini` to
  `pioarduino/platform-espressif32` 55.03.313 (ESP-IDF 5.5.6). Bump it by
  picking a newer tag.
- Per-board configuration is layered: `sdkconfig.defaults`, then
  `sdkconfig.defaults.esp32` or `sdkconfig.defaults.esp32s3`. The generated
  `sdkconfig.<env>` files are not tracked.

## After changing signatures or art

Both are compiled to C and the generated files are committed:

```sh
python3 tools/sigs/compile.py    # signatures/*.json -> components/classifier/sigs.gen.{h,c}, signatures/README.md
python3 tools/art/compile.py     # art/*.json        -> components/ui/art.gen.{h,c}
python3 tools/art/banner.py      # art/fish.json     -> docs/img/banner.svg (README title)
tests/host/run.sh                # classifier (91), behaviour (35), Remote ID decoder (62)
```

Add a case to `tests/host/test_classifier.c` for every new signature.

To draw or animate sprites, run `python3 tools/art/editor.py` and open
http://127.0.0.1:8030. Saving there runs the art compiler for you; see the
[sprite schema](art-schema.md#drawing-in-the-browser).

## Releases

Tag `main` (`git tag -a v0.2.0 -m "..."`) and push the tag. The Release
images workflow (`release.yml`) builds both boards from a fresh checkout,
merges each into one image with `tools/pio/release_images.py`, checks that
each says the tag's version, and attaches them with `SHA256SUMS` to the
GitHub release, creating it if needed. Only the boards in the workflow's
`RELEASE_BOARDS` get an image: for now the S3, while the T-Display v1.1
stays on v0.1.5 until a release has been tested on one (its `HELD_BACK`
text goes in the release notes). Write the notes on the release
page. To rebuild images for an existing tag, run the workflow by hand with
that tag.

## Continuous integration

On every pull request to `main`: pre-commit (formatting, cppcheck,
gitleaks) and the host tests. When the change touches more than docs
(`*.md`, `docs/`, `LICENSE`), also a PlatformIO build of
both boards with `pio check`, a CycloneDX SBOM scanned for known
vulnerabilities, and Semgrep. A newer push to the same pull request
cancels the run it replaces.

Weekly (Mondays): CodeQL, Semgrep, and `platform-watch.yml`, which opens
an issue when the PlatformIO platform pinned in `platformio.ini` falls
behind upstream. CodeQL takes about 25 minutes, so it isn't run on every
push; start it by hand from the Actions tab when a change deserves it.
Its findings, like Semgrep's, are kept as a run artifact for two weeks.

## This site

```sh
uvx --with-requirements docs/requirements.txt mkdocs serve          # preview at http://127.0.0.1:8000
uvx --with-requirements docs/requirements.txt mkdocs build --strict # output in site/
```

Pages live in `docs/`. Several include files from elsewhere in the repo so
there is one source for each. On GitHub such a page shows a link to the
file; `tools/docs/hooks.py` swaps in its content when the site is built:

| Page | Source |
|---|---|
| Features, Limits, Build and flash | marked sections of `README.md` |
| Signature catalogue | `signatures/README.md`, generated from `signatures/*.json` by `tools/sigs/catalogue.py` |
| Signature details | `signatures/details.md`, generated the same way |
| Signature schema | `tools/sigs/schema.md` |
| Sprite and icon schema | `tools/art/schema.md` |
| Changelog | `CHANGELOG.md` |
