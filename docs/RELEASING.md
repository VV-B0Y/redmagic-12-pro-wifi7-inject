# Release Process

How to cut a release of this project, so it's the same steps every time instead of
whatever's remembered at the moment. Releases are a KernelSU module zip + (optionally) the
RM12 RF tile APK, published as GitHub Release assets — **never committed to git**
(`releases/*.zip`, `releases/*.apk`, and the generated `SHA256SUMS` are all gitignored;
build it, test it, upload it to the Release, done).

## 1. Decide the version number

Bump for any user-visible change to the shipped module zip or APK: new capability, fixed
bug, changed compatibility target (new kernel build). Follow `vMAJOR.MINOR` (matches the
existing `v1.0`/`v1.1` tags) — there's no project convention yet for a patch digit; add one
(`v1.1.1`) only if you need to ship a fix with zero feature change.

## 2. Update version strings in the module itself

Edit `build_ksu_module.py`:
- `MODULE_PROP` → bump `version=` and `versionCode=` (an integer that must increase each
  release — KernelSU uses it to detect updates).
- `OUT_ZIP` → update the filename to match the new version.
- Update `CUSTOMIZE_SH`'s printed banner version string too, so the on-device install log
  matches what was actually installed.

If the kernel build target changed (new OTA, different `uname -r`), rebuild **every**
`.ko` under `prebuilt/` against the new kernel first (see `kernel/build.sh` and
`kernel/build_{mt76,ath9k,rtl}.sh`) and update the "Tested Environment" / compatibility
notes in the README — don't ship a zip whose modules silently target a kernel the docs no
longer describe.

## 3. Build the zip and generate checksums

```sh
python build_ksu_module.py
```

This writes `releases/rm12_wifi7_rfctl-<version>.zip` and `releases/SHA256SUMS` (covering
every `.zip`/`.apk` currently in `releases/`). **Delete any stale zip from a previous
version out of `releases/` before running this** — `write_sha256sums()` hashes everything
it finds there, and a leftover old zip will end up in `SHA256SUMS` alongside the new one,
which is confusing even though it's otherwise harmless (it's gitignored, not published
unless you upload it).

Sanity-check the build output: the script prints every file it packed and its size — skim
for anything missing (e.g. a `.ko` that didn't get rebuilt) or unexpectedly 0 bytes.

## 4. Smoke-test on the actual device before tagging anything

At minimum, run through [docs/INSTALL.md](INSTALL.md) Steps 2–3 with the **freshly built**
zip (not an old one) on the real device: install, `rm12-init`, `rfctl safety`, `rfctl
status`, and exercise at least one capability that changed in this release (e.g. if you
touched `rm12-usbwifi`, actually plug in a dongle). Don't tag a release you haven't run.

## 5. Tag and push

```sh
git tag -a vX.Y -m "vX.Y — <one-line summary>"
git push origin main --tags
```

Use an annotated tag (`-a`), not a lightweight one, so the tag carries its own message
independent of whatever commit it points at.

## 6. Publish the GitHub Release

On the [Releases](https://github.com/VV-B0Y/redmagic-12-pro-wifi7-inject/releases) page:
"Draft a new release" → pick the tag you just pushed → upload:
- `releases/rm12_wifi7_rfctl-<version>.zip`
- `releases/SHA256SUMS`
- `releases/rm12-rf-tile-*.apk`, if it changed this release

Write release notes covering what's new since the last tag (skim `git log
<prev-tag>..<new-tag> --oneline` for the raw material) and restate the compatibility
pin (exact `uname -r`) the way the existing v1.0/v1.1 release notes do — that line is
load-bearing for anyone deciding whether to install.

## 7. Update the README's download links

The README's "Quick Install" section hardlinks the latest release's zip URL
(`.../releases/download/vX.Y/rm12_wifi7_rfctl-vX.Y.zip`) — update that link to the new tag
and version in the same commit (or a fast-follow commit) so the README never points at a
stale release.

## Verifying a release asset's checksum without re-downloading `SHA256SUMS`

GitHub computes and shows a SHA-256 digest for every release asset on its own (expand the
"Assets" list on a release page, next to each file). `SHA256SUMS` exists so someone can
verify everything in one `sha256sum -c` instead of clicking "copy digest" per file — but
either source is authoritative, and they should always agree (if they don't, something
went wrong with the upload; re-upload rather than trusting either blindly).
