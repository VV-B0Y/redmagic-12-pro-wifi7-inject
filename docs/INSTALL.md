# Install Guide — RedMagic 12 Pro Wi-Fi 7 Monitor + TX Suite

A repeatable, step-by-step install for anyone with the **exact same device and kernel
build** this project targets. If any check in Step 0 doesn't match, stop and read
"If your kernel build doesn't match" below before doing anything else — the tooling fails
safely in that case, but it won't work until you rebuild.

> **Authorized use only.** See the disclaimer at the top of the [README](../README.md) and
> [SECURITY.md](../SECURITY.md) before you go further. Own hardware / lab / explicit
> written authorization only.

## Step 0 — Confirm you're on the supported hardware/kernel

On the phone (any shell with ADB or a terminal app, no root needed for this step):

```sh
getprop ro.product.device        # expect: NX819J (or NX819J_A)
getprop ro.boot.flash.locked     # expect: 1 (locked bootloader — this project does not need it unlocked)
uname -r                         # expect: 6.18.21-android17-5-gedb80646c73d-ab16663371-4k
```

If `uname -r` doesn't match exactly, **stop here** — see "If your kernel build doesn't
match" below. Everything past this point assumes an exact match.

## Step 1 — Get temp-root (per boot; this project does not need an unlocked bootloader)

This project runs entirely from a **KernelSU LKM temp-root** granted after each boot — no
`/boot` or `/vendor_dlkm` flashing, no unlocked bootloader. The chain used to validate this
project is **Shizuku → Shark-en → KernelSU** (see
[docs/BUILD_AND_RESEARCH_LOG.md](BUILD_AND_RESEARCH_LOG.md) for the full history of how
that chain was put together on this device). In short, each boot:

1. Grant Shizuku its ADB-based permission (once per boot, via the Shizuku app/ADB).
2. Use Shark-en to escalate that into a KernelSU LKM temp-root grant.
3. Confirm root: `adb shell su -c id` should show `uid=0`.

If you already have a different, working temp-root path to KernelSU on this exact device,
that's fine — this project only needs KernelSU's module system and `su`, not any specific
rooting chain.

## Step 2 — Install the tooling

Pick **one** of these. Option A is recommended; keep Option B only as a fallback (e.g. no
KernelSU Manager UI handy).

### Option A — Drop-in KernelSU module (recommended)

1. Download the latest release's `rm12_wifi7_rfctl-*.zip` **and** its `SHA256SUMS` from
   [Releases](https://github.com/VV-B0Y/redmagic-12-pro-wifi7-inject/releases).
2. Verify the zip before installing a kernel module from the internet:
   ```sh
   sha256sum -c SHA256SUMS --ignore-missing
   ```
   This must print `OK` for the zip you're about to install. If it doesn't, **do not
   install it** — re-download, and if it still fails, open an issue.
3. KernelSU Manager → Modules → Install → pick the zip. No reboot required.
4. (Optional but recommended) Install `rm12-rf-tile-v1.0.apk` from the same release, grant
   it root once in KernelSU Manager, and add the **RM12 RF** tile to your Quick Settings
   shade.

### Option B — 1-command ADB installer (fallback, PC-driven)

```sh
python install_rm12_adb.py
```

This pushes the same payload the KSU module ships and runs the same
`scripts/rm12-sync-payload` under the hood — there's no second copy of the install logic,
so the two paths can't drift apart. Use this if you'd rather drive the install from a PC
than through KernelSU Manager, or the Manager UI isn't available.

## Step 3 — Verify the install

After install (and after every reboot + temp-root grant), run:

```sh
rm12-init          # 1-tap bootstrap: sync payload, heal chroot storage, re-block OTA, start watchdog, safety check
rfctl safety        # read-only: AVB state, RO-mount state, OTA-blocker state, dmesg, thermal
rfctl status         # current radio mode (managed vs monitor), tx_max_fps, watchdog state
```

You're good to go if `rfctl safety` reports no red flags and `rfctl status` shows
`managed` (stock Wi-Fi, untouched). From here, see the README's "CLI Quick Reference" for
the actual tools (`rm12-wifi`, `rm12-wifite`, `rm12-usbwifi`, …) — or just run `rfctl` for
the interactive menu.

If you installed the RM12 RF Quick-Settings tile, tapping it after a reboot does the same
`rm12-init` step for you.

## If your kernel build doesn't match

Every `.ko` in the release zip (the injector + the three external-adapter stacks under
`prebuilt/ext80211/`) is compiled for one exact kernel build string. A mismatch is a
**safe, loud failure** — `insmod` refuses to load a module built for a different kernel
(vermagic check) rather than doing anything risky. It just won't work until you rebuild:

1. Set up the same build environment this project uses (Clang/LLVM toolchain, your own
   device's kernel source tree with headers, out-of-tree module build). The exact flags
   and GKI-specific source patches needed are in `kernel/build.sh` (the injector) and
   `kernel/build_{mt76,ath9k,rtl}.sh` (external adapters) — read those scripts, they are
   the actual recipe, not just a reference to one.
2. Rebuild the modules that don't match your kernel (likely all of them, since they're
   all pinned to the same build string).
3. Replace the corresponding files under `prebuilt/` with your rebuilt `.ko`, or push them
   directly with `adb push <your.ko> /data/local/tmp/` and re-stage via
   `rm12-sync-payload` (see `install_rm12_adb.py` for the exact staging flow).
4. Re-run Step 3 above to verify.

This project does not currently support "any RedMagic 12 Pro" or "any 6.18 kernel" out of
the box — it supports **this one build**, by design, so the compatibility story stays
honest. If you get it running on a different build, consider opening a PR with your
`build_*.sh` diffs; that's how support for more builds would actually grow.

## Uninstall

### If installed via KernelSU Manager (Option A)
KernelSU Manager → Modules → remove the module, then reboot. This runs the module's own
`uninstall.sh`, which unloads `rm12_mon_inject`, removes the installed scripts from
`/data/adb/ksu/bin/` and from any Kali/Stryker chroot, and cleans up the per-boot symbol
cache. Nothing outside `/data/adb` and `/data/local` is ever touched, so there is nothing
under `/system`, `/vendor`, or any locked partition to undo.

### If installed via the ADB installer (Option B)
There's no separate uninstall script for this path yet — the install is just files under
`/data/local/tmp` and `/data/adb/ksu/bin` plus whatever `rm12-sync-payload` staged into
your chroots. See `scripts/rm12-sync-payload` and the KSU module's `uninstall.sh` (inside
`build_ksu_module.py`'s `UNINSTALL_SH`) for the exact file list to remove by hand, or just
install the KSU module (Option A) once to get a clean `uninstall.sh` to run.

### Either way, to undo a live radio state before uninstalling
```sh
rm12-wifi managed    # restore normal Android Wi-Fi (auto-reconnects in ~3s)
rm12-wifi reset       # full stock qca_cld3_fig_v2 reload, if something feels stuck
```
A reboot alone also clears everything — the companion LKM is RAM-only and never survives
a reboot on its own; only the KSU module (which re-loads it on the next temp-root grant)
persists.

## Troubleshooting quick-reference

| Symptom | Likely cause | Fix |
|---|---|---|
| `insmod: ... Exec format error` / module refuses to load | kernel build mismatch (vermagic) | See "If your kernel build doesn't match" above |
| `rfctl safety` flags AVB/RO-mount/OTA issues | locked-partition state changed (e.g. after an OTA slipped through) | Re-run `rm12-init` (re-applies the OTA blocker); if partitions were actually modified, this project's safety model no longer holds — do not continue until you understand why |
| External USB adapter not detected | wrong dongle plugged, or OTG power-management not applied | `rm12-usbwifi status` first; see [docs/EXTERNAL_ADAPTERS.md](EXTERNAL_ADAPTERS.md) for the full gotcha list |
| Kali/Stryker chroot can't see `/sdcard` or storage looks wiped | **stop** — see the raw-bind storage-wipe hazard noted in the README/ROADMAP safety constraints before touching storage mounts again | `rm12-init`'s `heal_chroot_storage()` step is the safe fix; never bind `/data/media/0` into a chroot `/sdcard` by hand |
| `SPECTRAL_SCAN_START` returns `EPERM` | expected — see [docs/ROADMAP.md](ROADMAP.md) M1 status | Not a bug; sensing is shelved/deprioritized on this driver build |
