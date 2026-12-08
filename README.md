# RedMagic 12 Pro (SM8975) Internal Wi-Fi 7 Monitor + Raw 802.11 TX Companion

Real 2-way over-the-air dual-band (2.4 GHz & 5 GHz) monitor mode + raw 802.11 packet injection on the **RedMagic 12 Pro (`NX819J-UN`, `SM8975` / `kaanapali`, Android 17, GKI `6.18.21-android17-5`)** with a **locked bootloader + KernelSU LKM temp root**, without replacing or flashing the stock 21 MB `qca_cld3_fig_v2.ko` driver.

> **Full end-to-end build & research log:** See [BUILD_AND_RESEARCH_LOG.md](BUILD_AND_RESEARCH_LOG.md) for the complete chain from **Shizuku → Shark-en → KernelSU** through GKI `6.18.21` prep, `rm12_mon_inject.ko` kernel engineering, chroot `nsenter` Wi-Fi control, and all tools/sources used.

## Architecture

- **100% Stock RX & Managed Wi-Fi:** Keeps `/vendor_dlkm/lib/modules/qca_cld3_fig_v2.ko` (`v5.2.1.173O`) untouched, preserving full stock monitor RX and 1200 Mbps WPA3-SAE managed Wi-Fi.
- **Tiny Companion LKM (`rm12_mon_inject.ko`, ~383 KB):**
  - Resolves 19 stock `qca_cld3_fig_v2.ko` symbols from `/proc/kallsyms` (cached per boot in `/dev/.rm12_syms.cache`) and invokes them inside `__nocfi` wrappers to satisfy ARM64 KCFI.
  - Implements the **Hidden STA vdev bypass** (`vdev_id = 2`, `WMI_VDEV_TYPE_STA = 2` + virtual peer + `VDEV_START` + `VDEV_UP`) because Qualcomm Wi-Fi 7 (`fig_v2`) firmware drops `WMI_MGMT_TX_SEND_CMDID` frames on `WMI_VDEV_TYPE_MONITOR`.
  - Sets the exact WMI `phy_mode` per band (`WMI_HOST_MODE_11A = 0` for 5 GHz, `WMI_HOST_MODE_11G = 1` for 2.4 GHz) and **auto-tracks the live RX channel inside the kernel** via `wlan_get_operation_chan_freq(vdev 0)` before every TX—so even tools hopping channels over raw `nl80211` (bypassing the `iw` shim) automatically transmit on the active channel with zero WMI churn.
  - Routes radiotap-stripped 802.11 frames through a bounded process-context workqueue (`rm12_tx_work`, runtime-tunable `tx_max_fps` 1–500, default 120, 64-frame cap) to `wlan_mgmt_txrx_mgmt_frame_tx`.
  - Includes a `__nocfi` post-OTA `self_peer` pointer sanity check at module init and hooks `ndo_stop`/`ndo_open` with a mutex + drain guard so `wlan0` down/up bounces never trigger use-after-free panics.
  - Exposes live sysfs telemetry & controls at `/sys/module/rm12_mon_inject/parameters/{tx_freq,tx_max_fps,tx_ok,tx_err}`.
- **Chroot-Native Android Wi-Fi Control (`nsenter`):**
  - Uses `nsenter -t 1 -m -r -S 2000 -G 2000 -- /system/bin/cmd wifi` so `rm12-wifi` and `rm12` cleanly disable and restore Android's `ClientModeManager` directly from inside Kali NetHunter or Stryker chroots without leaving Wi-Fi stuck unable to scan.

## Verified Hardware Results (2-Way OTA)

- **5 GHz Ch 161 (`5805 MHz`):** `692 packets / 27 beacons / 5 APs` in 2s RX; `aireplay-ng -9 wlan0` → **`Injection is working!`** (`Found 4 APs`, `tx_err=0`).
- **2.4 GHz Ch 6 (`2437 MHz`, after cross-band tune without reload):** `1,247 packets / 201 beacons / 22 APs` in 2s RX; `aireplay-ng -9 wlan0` → **`Injection is working!`** (`Found 24 APs`, `tx_err=0`).
- **Managed Wi-Fi Restore (from Android, Kali chroot, or Stryker chroot):** Reconnects automatically in ~3 seconds with zero manual toggle.

## Repository Layout

```text
redmagic-12-pro-wifi7-inject/
├── kernel/
│   ├── rm12_mon_inject.c      # Companion LKM source (GKI 6.18.21, ARM64 KCFI)
│   ├── Makefile               # Out-of-tree module Makefile
│   └── build.sh               # Portable Clang/LLVM build helper
├── prebuilt/
│   └── rm12_mon_inject.ko     # Built for 6.18.21-android17-5-gedb80646c73d-ab16663371-4k
├── scripts/
│   ├── rfctl                  # Interactive 1-word playbook, radio & safety menu (rm12 alias)
│   ├── rm12-wifi              # CLI operator harness (status/mon/tune/hop/health/managed/reset)
│   ├── mon-on / mon-off       # Convenience wrappers delegating to rm12-wifi
│   ├── iw                     # Chroot shim syncing tx_freq on every channel/freq change
│   ├── airmon-ng              # Chroot shim recognizing qca_cld3_fig_v2 + rm12_mon_inject
│   └── hcxdumptool            # Chroot shim preventing qca_cld3 down/up wedges on internal wlan0
├── releases/
│   └── rm12_wifi7_rfctl-v1.0.zip  # Drop-in KernelSU / Magisk module (recommended!)
├── build_ksu_module.py            # Rebuilds the drop-in KernelSU module ZIP
└── install_rm12_adb.py            # Alternative 1-command ADB installer (Android + Kali + Stryker)
```

## Quick Install

### Option A: Drop-In KernelSU Module (Recommended)
1. Download [`releases/rm12_wifi7_rfctl-v1.0.zip`](releases/rm12_wifi7_rfctl-v1.0.zip) onto your phone.
2. Open **KernelSU Manager → Modules → Install** and select `rm12_wifi7_rfctl-v1.0.zip`.
3. Installs immediately with **no reboot required** (safe for locked-bootloader Shark-en temp root). Auto-syncs `rfctl`, `rm12` alias, `rm12-wifi`, `rm12_mon_inject.ko`, and all shims into Android, Kali NetHunter, and Stryker.
4. Tap the **▶ Action** button on the module card inside KernelSU Manager anytime to run `rfctl safety` + `rfctl status`.

### Option B: 1-Command ADB Installer
Requires USB/Wi-Fi ADB and KernelSU root (`su`). Nothing is flashed to locked partitions—everything installs strictly under `/data/adb/ksu/bin/`, `/data/local/nhsystem/`, and any detected Kali/Stryker chroots.

```bash
python install_rm12_adb.py
# Or specify device serial / adb path:
python install_rm12_adb.py --serial <DEVICE_SERIAL> --adb /path/to/adb
```

## Usage

### Interactive Menu (`rfctl`, alias `rm12`)
Run `rfctl` from **Android root shell**, **Kali NetHunter Terminal**, or **Stryker Terminal**:
- `[1]` **Smart Passive Survey** — timed passive scan (default: 12 primary non-DFS dual-band channels), ranks channels by AP density, filters to APs with active clients sorted by client count & RSSI, and lets you select an AP number to lock & passively capture
- `[2]` Passive Spectrum Monitor (`2.4 / 5 / Dual-band`, optional `.cap` save to `/root/captures/`)
- `[3]` Channel-Locked Capture (lock channel + optional BSSID filter)
- `[4]` Dual-Band TX/RX Self-Test (`5 GHz Ch 161` + `2.4 GHz Ch 6`)
- `[5]` Auto Channel-Hopper (`2g / 5g / all / custom`)
- `[6]`–`[0]` Direct radio controls (`mon`, `tune`, `health`, `managed`, full `reset`)
- `[h]` **Device Integrity & Safety Check (RO)** — verifies locked bootloader/AVB (`green`), read-only verified mounts, SELinux/kernel hygiene, `dmesg` oops/SSR count, battery/SoC thermals, and OTA blocker status
- `[u]` **OTA Update Blocker** — reversible, reboot-persistent toggle (`pm disable-user --user 0` on `com.zte.zdm*` FOTA packages + `ota_disable_automatic_update=1`) so system OTAs don't patch out temp root

### CLI Shortcuts
```sh
rfctl safety             # Read-only device integrity, AVB, RO-mount, OTA & thermal check
rfctl ota block          # Block RedMagicOS/ZTE FOTA updates (reversible: 'rfctl ota unblock')
rfctl ota status         # Check OTA blocker status
rfctl mon 6              # Enable monitor + TX on 2.4 GHz Ch 6 (2437 MHz)
rfctl mon 161            # Enable monitor + TX on 5 GHz Ch 161 (5805 MHz)
rfctl tune 36            # Tune monitor + Hidden STA tx_freq to Ch 36 (5180 MHz)
rfctl hop all 0.4        # Auto-hop 2.4 + 5 GHz
rfctl health             # 2-second live RX packet/beacon health check
rfctl managed            # Restore normal Android Wi-Fi & auto-reconnect
rfctl reset              # Full stock qca_cld3_fig_v2 reload
```

### Stryker App Settings
- **Start Monitor Mode:** `rm12-wifi mon 6` *(or `mon-on`)*
- **Stop Monitor Mode:** `rm12-wifi managed` *(or `mon-off`)*
- **Interface:** `wlan0`
