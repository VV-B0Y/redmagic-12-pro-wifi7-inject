# RedMagic 12 Pro (`SM8975`) — Internal Wi-Fi 7 Monitor + Raw 802.11 TX Suite

2-way over-the-air dual-band (**2.4 GHz & 5 GHz**, with 6 GHz `5925–7125 MHz @ 320 MHz` FCC regdom confirmed on hardware) monitor mode + raw 802.11 packet injection on the **RedMagic 12 Pro (`NX819J` / `SM8975` / `kaanapali`, Android 17, GKI `6.18.21-android17-5`)** with a **locked bootloader + KernelSU LKM temp root**, without replacing or flashing the stock 21 MB `qca_cld3_fig_v2.ko` driver.

> **Authorized use only.** This builds monitor-mode, raw-injection, deauth, and handshake-capture/crack tooling. Use it only on your own hardware and networks, or networks you have explicit written authorization to test. This is solo research software, validated against one exact kernel build on one device (see "Tested Environment" below) — it is not a supported product, and no warranty or support is implied. See [SECURITY.md](SECURITY.md).

## Tested Environment

Everything prebuilt in this repo's releases targets **this exact configuration**. A
different kernel build string means the prebuilt `.ko` files won't load — see
[docs/INSTALL.md](docs/INSTALL.md) for how to check and what to do if yours differs.

| | |
|---|---|
| **Device** | RedMagic 12 Pro, `NX819J` / `NX819J_A` (Qualcomm `SM8975` / `kaanapali`) |
| **OS** | Android 17 (`RedMagicOS12.0.11_GB`), locked bootloader (`ro.boot.flash.locked=1`, `verifiedbootstate=green`) |
| **Kernel** | GKI `6.18.21-android17-5-gedb80646c73d-ab16663371-4k` (ARM64, KCFI enabled) — check with `uname -r` |
| **Stock Wi-Fi driver** | `/vendor_dlkm/lib/modules/qca_cld3_fig_v2.ko`, `v5.2.1.173O` (untouched, never replaced) |
| **Root** | KernelSU LKM temp-root (RAM-only), via Shizuku → Shark-en → KernelSU — see [docs/BUILD_AND_RESEARCH_LOG.md](docs/BUILD_AND_RESEARCH_LOG.md) |

## Documentation Map

This README is the overview. Everything else lives in [`docs/`](docs/):

| Doc | What it's for |
|---|---|
| [docs/INSTALL.md](docs/INSTALL.md) | **Start here to install.** Repeatable step-by-step setup, verification, troubleshooting, and uninstall for this exact device/kernel. |
| [docs/EXTERNAL_ADAPTERS.md](docs/EXTERNAL_ADAPTERS.md) | External USB Wi-Fi adapter bring-up, staging, and the GKI build gotchas behind them. |
| [docs/PREBUILT_PROVENANCE.md](docs/PREBUILT_PROVENANCE.md) | Where every bundled `.ko`/firmware binary actually comes from, and its license. |
| [docs/ROADMAP.md](docs/ROADMAP.md) | The research vision beyond what's shipped — read this as notes-to-self, not a release plan. |
| [docs/RELEASING.md](docs/RELEASING.md) | How a release gets cut (for whoever cuts the next one, including future-me). |
| [docs/BUILD_AND_RESEARCH_LOG.md](docs/BUILD_AND_RESEARCH_LOG.md) | The full end-to-end history of how this was built, for deep background only. |
| [CHANGELOG.md](CHANGELOG.md) | What changed in each release, in-repo. |
| [SECURITY.md](SECURITY.md) | Authorized-use statement, supported-state notes, how to report a real bug. |

## Highlights

- **100% Stock RX & Managed Wi-Fi:** Keeps `/vendor_dlkm/lib/modules/qca_cld3_fig_v2.ko` (`v5.2.1.173O`) completely untouched. Locked bootloader (`ro.boot.flash.locked=1`, `verifiedbootstate=green`) and all verified partitions remain read-only.
- **385 KB Companion LKM (`rm12_mon_inject.ko`):**
  - Resolves 19 stock `qca_cld3_fig_v2` symbols from `/proc/kallsyms` (cached per boot in `/dev/.rm12_syms.cache`) and invokes them inside `__nocfi` wrappers to satisfy ARM64 KCFI.
  - **Hidden STA vdev bypass** (`vdev_id = 2`, `WMI_VDEV_TYPE_STA = 2` + peer + `VDEV_START` + `VDEV_UP`) with exact per-band `phy_mode` (`WMI_HOST_MODE_11A = 0` for 5 GHz, `WMI_HOST_MODE_11G = 1` for 2.4 GHz).
  - **In-kernel live channel tracking** via `wlan_get_operation_chan_freq(vdev 0)` before every TX — tools hopping over raw `nl80211` transmit on the active channel automatically.
  - Bounded process-context workqueue (`tx_max_fps` 1–500 tunable via sysfs, default `120`), `__nocfi` `self_peer` post-OTA pointer validation, and mutex + drain guard on `ndo_stop`/`ndo_open`.
- **Smart Auto-Channel & Weighted Hopper (`rm12-wifi mon` / `scan-rank` / `hop smart`):**
  - Reads Android's cached `cmd wifi list-scan-results` in <0.2s before switching modes, scores every 2.4 & 5 GHz channel by AP count + RSSI, and automatically tunes onto the #1 best channel.
  - `rm12-wifi hop smart` hops exclusively across populated channels instead of wasting airtime on empty channels.
- **30-Minute `AF_PACKET` Auto-Managed Watchdog (`rm12-watchdog`):**
  - Monitors the kernel's `/proc/net/packet` for *any* raw `AF_PACKET` socket bound to `wlan0` (catches every monitor-mode tool, custom script, or scanner automatically) plus foreground Stryker. If idle in `con_mode=4` for 30 minutes (configurable via `rm12-watchdog set <min>`), automatically restores managed Wi-Fi.
- **Native Android Quick-Settings Tile & Control App (`RM12 RF` v1.1):**
  - Swipe down from the status bar to toggle `Smart MON ↔ Managed` with live subtitle (`MON · 5805MHz · TX:6`), or open the app for 1-tap `Smart MON`, `2.4G`, `5G`, `Scan Rank`, `Watchdog ON/OFF`, `Safety Check`, `Full Reset`, and `rm12-init`.
- **Rock-Solid Chroot & FUSE Hygiene:**
  - PATH-independent `iw` shim with a **same-channel `-110` guard** (prevents `qca_cld3_fig_v2`'s `-ETIMEDOUT` on no-op same-frequency sets).
  - `heal_chroot_storage()` repairs stale or missing Kali & Stryker `/sdcard` mounts by binding the FUSE view (`/storage/emulated/0/...`). It never binds raw `/data/media/0`: NetHunter's `bootkali_init` can't detect such a mount and runs `rm -rf` through it, wiping internal storage.
  - **1-Tap Post-Reboot Bootstrap (`rm12-init`)** syncs payload, heals storage mounts, verifies the reversible RedMagicOS/ZTE FOTA OTA blocker, starts `rm12-watchdog`, and runs `rfctl safety`.
- **External USB Wi-Fi Adapters (`rm12-usbwifi`), prebuilt — no on-device build step:** Three out-of-tree driver stacks built against the stock GKI `6.18.21` kernel — **MT7612U** (`mt76x2u`), **AR9271** (`ath9k_htc`), and a ported **RTL8812AU** (`88XXau`, vendor FullMAC) — bring up a second radio (`wlanN`) alongside the internal `wlan0`, with monitor RX + injection TX verified on all three. They ship prebuilt in the drop-in module and are staged automatically by `rm12-sync-payload`, same as `rm12_mon_inject.ko`. `rm12-usbwifi up` auto-detects the plugged dongle, applies the OTG power-management fixes it needs, and brings it up; clean down-before-unplug hot-swapping between adapters is proven across repeated cycles with no reboot. See [docs/EXTERNAL_ADAPTERS.md](docs/EXTERNAL_ADAPTERS.md).
- **Guided Handshake Hunt (`rm12-wifite` / `rfctl` → `[a]`):** A wifite-style flow — scan, ranked target table, pick targets (single/list/range/all), then per-target deauth-assist + capture + crack. Capture and cracking are decoupled (auto-crack is opt-in) and cracking runs detached/niced so Wi-Fi comes back immediately instead of blocking on the dictionary run.
- **Stryker / NetHunter Hardening:** A scoped, one-shot restore watchdog (`rm12-stryker-restore-watch`) returns the radio to managed Wi-Fi automatically after a Stryker-driven capture ends by success, failure, abort, or crash — independent of the Stryker process, and it never reverts while a capture socket or injector TX is still active. `rm12-sync-payload` also hardens NetHunter's chroot bootstrap against the raw-`/sdcard`-bind storage wipe, and prunes its own retired/renamed shims on resync without touching unrelated tools.
- **Wi-Fi Sensing Research (exploratory, deprioritized):** `src/rm12-sense/` and `kernel/rm12_wifi_sense.c` / `rm12_cfr_*.c` hold the spectral/CFR ("Wi-Fi-as-radar") research — a companion LKM that can clear the stock driver's firmware-level spectral feature-gate and runtime-enable the CFR component. A usable capture/egress pipeline on top of that was more effort than this project currently has time for, so **it is shelved, not active work** — archived in the repo rather than wired into the main tools. See [docs/ROADMAP.md](docs/ROADMAP.md).

## Verified Live Hardware Benchmarks

### 2-Way Over-the-Air RX & Injection
- **5 GHz Ch 161 (`5805 MHz`):** `692 packets / 27 beacons / 5 APs` in 2s RX; `aireplay-ng -9 wlan0` → **`Injection is working!`** (`Found 4 APs`, `tx_err=0`).
- **2.4 GHz Ch 6 (`2437 MHz`, after raw `/usr/sbin/iw` cross-band hop):** `aireplay-ng -9 wlan0` → **`Injection is working!`** (`Found 27 APs`, `tx_err=0`, in-kernel `tx_freq` auto-tracked `5805 → 2437`).
- **Managed Wi-Fi Restore (Android, Kali, Stryker):** Auto-reconnects in ~3s.

### WMI/HTC Management TX Rate Curve (`2437 MHz`, 2s Probe-Request bursts, zero oops/SSR)
| `tx_max_fps` | `tx_ok` (2s) | `tx_err` (HTC backpressure) | Sustained Rate |
|---|---|---|---|
| `120` *(default)* | `150` | `90` | **~75 fps** |
| `250` | `210` | `290` | **~105 fps** |
| `400` | `248` | `552` | **~124 fps** |
| `500` | `255` | `745` | **~127 fps** |

## Repository Layout

```text
redmagic-12-pro-wifi7-inject/
├── kernel/
│   ├── rm12_mon_inject.c          # Companion LKM source (GKI 6.18.21, ARM64 KCFI) — monitor + inject
│   ├── rm12_wifi_sense.c          # Spectral feature-gate clear + CFR runtime-enable (research, shelved)
│   ├── rm12_cfr_{probe,enable,capture,sink_main,sink_tramp.S}  # CFR egress research modules (shelved)
│   ├── Makefile / build.sh        # Out-of-tree Clang/LLVM build helpers
│   └── build_{ath9k,mt76,rtl,cfr}.sh  # Per-driver out-of-tree build scripts
├── prebuilt/
│   ├── rm12_mon_inject.ko         # Built for 6.18.21-android17-5-gedb80646c73d-ab16663371-4k (385 KB)
│   └── ext80211/                  # Prebuilt external adapter .ko + firmware (mt76/ath9k/rtl), same kernel build
├── src/rm12-sense/                # Spectral/CFR capture core + motion detector (research, shelved)
├── android/
│   └── rm12-rf-tile/              # Native Android Quick-Settings Tile & Control App (Kotlin)
├── scripts/
│   ├── rfctl                      # Interactive 1-word playbook, radio & safety menu (alias: rm12)
│   ├── rm12-wifi                  # CLI harness (mon/scan-rank/tune/hop/health/safety/ota/managed/reset)
│   ├── rm12-wifite                # wifite-style guided scan -> target table -> deauth -> capture -> crack
│   ├── rm12-auto                  # Non-interactive/JSON orchestrator over rm12-wifite
│   ├── rm12-usbwifi               # Bring-up for external USB Wi-Fi adapters (mt76 / ath9k / 88XXau)
│   ├── rm12-init                  # 1-tap post-reboot bootstrap (sync + FUSE heal + OTA + watchdog + safety)
│   ├── rm12-sync-payload          # Syncs shims/.ko payload to Android + any chroot; prunes retired shims
│   ├── rm12-stryker-restore-watch # Stryker-scoped one-shot monitor->managed restore watchdog
│   ├── rm12-stryker-prefs         # Stryker custom-command guidance (encrypted prefs)
│   ├── rm12-mon-watchdog          # Kernel AF_PACKET auto-managed Wi-Fi watchdog daemon
│   ├── rm12-watchdog              # Watchdog CLI (status/on/off/set <min>/log)
│   ├── rf-triage                  # Optional 100% offline capture AI triage via local HTP0 NPU
│   ├── mon-on / mon-off           # Convenience wrappers delegating to rm12-wifi
│   ├── iw                         # PATH-independent shim with same-channel -110 guard & tx_freq sync
│   ├── airmon-ng                  # Chroot shim recognizing qca_cld3_fig_v2 + rm12_mon_inject
│   └── hcxdumptool                # Chroot shim protecting internal wlan0 from down/up -EINVAL wedges
├── docs/
│   ├── INSTALL.md                 # Repeatable install/verify/uninstall guide — start here
│   ├── EXTERNAL_ADAPTERS.md       # External USB Wi-Fi adapter bring-up, staging & gotchas
│   ├── PREBUILT_PROVENANCE.md     # Source + license for every binary under prebuilt/
│   ├── RELEASING.md               # How a release gets cut
│   ├── ROADMAP.md                 # RF-first research vision + sensing status (not a release plan)
│   └── BUILD_AND_RESEARCH_LOG.md  # Full end-to-end build history (deep background only)
├── releases/                      # Build output only — gitignored, not committed. Published as
│                                  #   GitHub Release assets by docs/RELEASING.md's process; a local
│                                  #   build of build_ksu_module.py lands here too.
├── CHANGELOG.md                   # What changed in each release
├── SECURITY.md                    # Authorized-use statement + how to report a real bug
├── build_ksu_module.py            # Builds the drop-in KernelSU module ZIP + releases/SHA256SUMS
└── install_rm12_adb.py            # Alternative 1-command ADB installer
```

## Quick Install

> **Compatibility:** every `.ko` in this release (`rm12_mon_inject.ko` + the external adapter stacks) is prebuilt for the exact kernel build in "Tested Environment" above. Check your own `uname -r` first. A mismatch fails safely — `insmod` refuses to load a `.ko` built for a different kernel (vermagic check) rather than doing anything risky — but it won't work until you rebuild the relevant module(s) against your own kernel with the scripts in `kernel/`.
>
> This is the short version. **For the full repeatable walkthrough — including verification, troubleshooting, and uninstall — see [docs/INSTALL.md](docs/INSTALL.md).**

### Option A: Drop-In KernelSU Module + Quick-Settings Tile (Recommended)
1. From [Releases](../../releases), download the latest `rm12_wifi7_rfctl-*.zip`, its `SHA256SUMS`, and optionally the `rm12-rf-tile-*.apk` (all three are release assets, not files in this repo). Verify the zip before installing a kernel module from the internet: `sha256sum -c SHA256SUMS --ignore-missing`.
2. Install the ZIP in **KernelSU Manager → Modules → Install** (no reboot required — safe for locked-bootloader temp root).
3. Install the `rm12-rf-tile` APK, grant root once in KernelSU Manager, and add the **RM12 RF** tile to your Quick-Settings shade.
4. After any reboot + Shark-en temp root, run `rm12-init` (or tap **Post-Reboot Init** in the `RM12 RF` app).

### Option B: 1-Command ADB Installer
```bash
python install_rm12_adb.py
```

## Which tool do I run?

There are several entry points because each specializes a different workflow, not because
they're redundant — this is the actual hierarchy:

- **`rfctl`** (alias `rm12`) — the interactive menu. If you're not sure what to run, run
  this. It wraps everything below.
- **`rm12-wifi`** — the engine underneath `rfctl`: channel scan/rank/tune/hop, mode
  switches (`mon`/`managed`/`reset`), the safety/health checks, OTA blocking. Scriptable
  directly if you don't want the menu.
- **`rm12-wifite`** — specializes `rm12-wifi` into a guided handshake-hunt flow (scan →
  ranked targets → pick → deauth → capture → crack). `rfctl`'s `[a]` option is this.
- **`rm12-auto`** — the same hunt flow as `rm12-wifite`, but non-interactive/JSON, for
  scripted or scheduled runs instead of a human picking targets.
- **`rm12-usbwifi`** — bring-up/teardown for the external USB adapters (MT7612U / AR9271 /
  RTL8812AU). Separate from the above because it manages a second radio, not the internal one.
- **`rm12-init`** / **`rm12-watchdog`** — bootstrap-after-reboot and the idle auto-restore
  daemon. You normally don't call these directly; `rm12-init` runs on temp-root grant and
  the KSU module wires it up.

The CLI reference below lists the commands you'll actually type day to day.

## CLI Quick Reference
```sh
rm12-init                # 1-tap post-reboot bootstrap (sync + FUSE heal + OTA + watchdog + safety)
rm12-wifi scan-rank      # Rank nearby 2.4 & 5 GHz channels by AP density + RSSI (read-only)
rm12-wifi scan-aps       # List ALL APs in range, ranked by # of associated clients (wifite-style table)
rm12-wifi handshake      # Interactive: scan -> pick AP(s) (1 / 1,3,5 / 2-4 / all) -> capture + validate + crack
rm12-wifi handshake all  # Mass capture (Stryker-style all-channel airodump + mdk4) with live handshake counter
rm12-wifi hs-check <cap> # Validate/analyse a capture (tshark + cowpatty + aircrack + hcxpcapngtool crackable-pair check)
rfctl hunt / rm12-wifite hunt   # Guided: scan -> ranked target table -> pick (1,3-5 or all) -> deauth/capture/crack
rm12-wifite scan         # Passive ranked scan only (no radio changes beyond scanning)
rm12-usbwifi up          # Auto-detect & bring up a plugged external adapter (MT7612U / AR9271 / RTL8812AU)
rm12-usbwifi status      # USB IDs, loaded modules, wlanN, firmware path
rm12-usbwifi down        # Unload all external adapter stacks + release the OTG wakelock
rm12-wifi mon            # Smart auto-select best channel and enable Monitor + Hidden STA TX
rm12-wifi mon 5805       # Override: enable Monitor + TX on 5 GHz Ch 161 (5805 MHz)
rm12-wifi hop smart 0.4  # Smart-hop across populated channels only
rm12-wifi tune 36        # Tune wlan0 + Hidden STA tx_freq to Ch 36 (5180 MHz)
rm12-wifi managed        # Restore normal Android Wi-Fi & auto-reconnect (~3s)
rm12-wifi reset          # Full stock qca_cld3_fig_v2 reload
rm12-watchdog status     # Check 30-min AF_PACKET auto-managed watchdog (set <min> / on / off)
rfctl safety             # Read-only AVB, RO-mount, OTA blocker, dmesg & thermal check
rfctl ota block          # Block RedMagicOS/ZTE FOTA updates (reversible: 'rfctl ota unblock')
```
