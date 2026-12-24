# Provenance of prebuilt binaries (`prebuilt/`)

This repo ships prebuilt kernel modules (`.ko`) and firmware blobs so `rm12-usbwifi` and
the companion injector work with no on-device build step. None of this code was written
from scratch by this project — it is other people's driver source, built against this
device's exact GKI `6.18.21-android17-5` kernel tree, sometimes with small compatibility
patches applied so it compiles on that kernel at all. This file records where each binary
actually comes from, so anyone `insmod`-ing them into their own phone (or auditing the
repo) isn't taking that on faith.

All of it is **GPL-licensed kernel driver code or redistributable firmware**, consistent
with this repo's own GPLv2 [LICENSE](../LICENSE) — nothing here is proprietary-relicensed.

## `prebuilt/rm12_mon_inject.ko`

This project's own code (`kernel/rm12_mon_inject.c`, this repo, GPLv2). Not third-party.
Resolves symbols from the stock vendor `qca_cld3_fig_v2.ko` at runtime via `/proc/kallsyms`
— it does not link against or embed any vendor driver source or binary.

## `prebuilt/ext80211/mt76/*.ko` — MediaTek MT7612U (`mt76x2u`)

- **Source:** the `mt76` driver stack (`drivers/net/wireless/mediatek/mt76/`) as shipped
  **in-tree in the device's own GKI `6.18.21-android17-5` kernel source** — not pulled from
  an external repo. Upstream origin is the Linux kernel's own `mt76` subtree
  (https://github.com/torvalds/linux, also mirrored at
  https://github.com/openwrt/mt76), licensed GPLv2.
- **Build:** `kernel/build_mt76.sh` — out-of-tree `modules_prepare` + `make modules`
  against this device's kernel output dir, linked against the vendor's loaded
  `cfg80211`/`mac80211` ABI (merged `Module.symvers`). No source patches needed beyond
  kernel config (`CONFIG_MT76x2U=m`).
- **License:** GPL-2.0 (kernel driver).

## `prebuilt/ext80211/ath9k/*.ko` — Atheros AR9271 (`ath9k_htc`)

- **Source:** `drivers/net/wireless/ath/ath9k/` from the same in-tree GKI `6.18.21` kernel
  source as above. Upstream origin is the Linux kernel's own `ath9k` subtree, GPLv2.
- **Build:** `kernel/build_ath9k.sh`. Two GKI-specific compatibility edits were made to the
  in-tree source before building (documented inline in that script):
  - `Kconfig`: dropped `select MAC80211_LEDS` (vendor `mac80211` on this GKI build was
    compiled without LED-trigger symbols; keeping the select would fail to link).
  - `hif_usb.c`: swapped two kernel-API calls not exported on this GKI build
    (`usb_get_urb` → `kref_get`, `usb_interrupt_msg` → `usb_bulk_msg`) for GKI-exported
    equivalents with identical semantics.
- **License:** GPL-2.0 (kernel driver).

## `prebuilt/ext80211/rtl/88XXau.ko` — Realtek RTL8812AU (`88XXau`, FullMAC)

- **Source:** the **aircrack-ng community fork** of Realtek's vendor RTL8812AU driver
  (https://github.com/aircrack-ng/rtl8812au), not the upstream Linux kernel tree — this
  chip's FullMAC driver was never merged upstream. Unlike `mt76`/`ath9k_htc` above, this
  one implements `cfg80211_ops` itself rather than relying on `mac80211`.
- **Build:** `kernel/build_rtl.sh`, against a local checkout of that fork, with two patches
  applied before building so it compiles against this kernel's ABI:
  - `rtl8812au_gki515_cfi.patch` — a CFI/GKI compatibility patch (sourced from this
    author's separate `rtwo-rf-ops` project, not from aircrack-ng upstream) adapting the
    driver for ARM64 KCFI + newer GKI kernels.
  - An inline `gki_compat.h` shim (added by `build_rtl.sh` itself) restoring
    `from_timer`/`del_timer_sync`/`del_timer`, which newer kernels renamed
    (`timer_container_of`/`timer_delete_sync`/`timer_delete`).
- **License:** GPL-2.0 (aircrack-ng's fork carries the same license as the original
  Realtek vendor driver release, GPLv2).
- **Pin the exact fork commit used for the shipped `.ko` here once rebuilt from a clean
  checkout** — not currently recorded; see the open item below.

## `prebuilt/ext80211/firmware/*`

| File | Chip | Origin |
|---|---|---|
| `mt7662.bin`, `mt7662_rom_patch.bin` | MT7612U | Standard MediaTek firmware blobs distributed via the [`linux-firmware`](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git) project. Not built by this project. |
| `htc_9271.fw` | AR9271 | Standard Atheros firmware blob, also distributed via `linux-firmware`. Not built by this project. |

`linux-firmware` blobs carry their own per-vendor redistribution terms (see that project's
`WHENCE` file for each blob's exact license) — generally redistributable, but **not GPL**
and not this repo's own license. They are bundled here only so `rm12-usbwifi` works
without a separate firmware-fetch step; they are not original or modified work of this
project.

## Open items

- The exact `rtl8812au` fork commit and the exact in-tree kernel commit used to build the
  `mt76`/`ath9k` modules are not currently pinned anywhere machine-readable. If these are
  ever rebuilt, record the commit hash (or kernel source tag) alongside the `.ko` here.
- `prebuilt/ext80211/firmware/*` are not covered by this repo's GPLv2 [LICENSE](../LICENSE)
  — they carry `linux-firmware`'s own per-file terms. Worth a one-line note in the top-level
  LICENSE file pointing here, so anyone skimming only `LICENSE` doesn't assume it covers
  everything in the repo.
- See each release's `SHA256SUMS` for the exact hash of the binaries actually shipped in
  that release's zip.
