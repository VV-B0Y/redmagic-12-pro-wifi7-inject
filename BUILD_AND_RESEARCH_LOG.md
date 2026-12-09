# RedMagic 12 Pro (SM8975) — End-to-End Temp Root, Kernel LKM & Wi-Fi 7 Injection Build Log

This document records the complete end-to-end workflow used to go from a **stock, locked-bootloader RedMagic 12 Pro (`NX819J-UN`, `SM8975` / `kaanapali`, Android 17, Kernel `6.18.21-android17-5`)** to a working **dual-band (2.4 GHz & 5 GHz) internal Wi-Fi 7 monitor + raw 802.11 packet injection** setup across **Android**, **Kali NetHunter**, and **Stryker**—without unlocking the bootloader or modifying any locked partitions.

---

## 1. Target Hardware & Software Baseline

| Component | Observed Value |
| --- | --- |
| **Device** | RedMagic 12 Pro (`NX819J` / `NX819J_A`, Qualcomm `SM8975` / `kaanapali`, 16 GB RAM) |
| **OS / Build** | `RedMagicOS12.0.11_GB`, Android 17 (SDK 37), Security Patch `2026-10-01` |
| **Kernel** | `6.18.21-android17-5-gedb80646c73d-ab16663371-4k #1 SMP PREEMPT Tue Oct 20 10:34:29 UTC 2026 aarch64` (ARM64, KCFI enabled) |
| **Bootloader** | Locked (`ro.boot.flash.locked=1`, `verifiedbootstate=green`) — **no flashing of `/boot`, `/init_boot`, or `/vendor_dlkm`** |
| **Stock Wi-Fi Driver** | `/vendor_dlkm/lib/modules/qca_cld3_fig_v2.ko` (`v5.2.1.173O`, ~21 MB, `vermagic=6.18.21-android17-5-maybe-dirty-4k`, Wi-Fi 7 `fig_v2` firmware `10097fff`) |
| **Root Stack** | Shizuku `13.6.0.r1086.2650830c` → Shark-en `2.5.27` → KernelSU `v3.3.1` (`ksud 3.3.1`, uapi `5`, LKM temp root in RAM) |
| **Chroots & Apps** | Kali NetHunter `2026.3` (`/data/local/nhsystem/kali-arm64`, KeX `v5.2.5-1`) & Stryker `6.5.1` (`/data/local/stryker/release`) |

---

## 2. Stage 1 — Locked-Bootloader Temp Root Chain

### Step 2.1: Shizuku (ADB / Wireless Debugging Privilege Bridge)
- **Source:** [RikkaApps/Shizuku](https://github.com/RikkaApps/Shizuku)
- **Role:** Provides an `adb` / `shell` (`uid=2000`) execution bridge directly on-device via Wireless Debugging so on-device utilities can launch privileged binaries without needing a PC tethered after startup.
- **Package / Installed Version:** `moe.shizuku.privileged.api` — **`13.6.0.r1086.2650830c`** (`versionCode=1086`)

### Step 2.2: Shark-en (Temporary Kernel Privilege Escalation & LKM Loader)
- **Repository Source:**
  - English fork: **[kpgc10kai/Shark-en](https://github.com/kpgc10kai/Shark-en)**
  - Upstream releases: **[Yunnijian/Shark-Releases](https://github.com/Yunnijian/Shark-Releases)**
- **Package / Installed Version:** `com.shark.kty` — **`2.5.27`** (`versionCode=20527`)
- **Role:** Uses Shizuku (`uid=2000`) as a launchpad to obtain temporary kernel privileges on the locked-bootloader stock GKI kernel and load the KernelSU LKM purely in RAM. Because no partitions are modified, root is temporary and clears cleanly on reboot (re-run Shizuku → Shark-en after a reboot).

### Step 2.3: KernelSU (`v3.3.1`, LKM Mode)
- **Source:** [tiann/KernelSU](https://github.com/tiann/KernelSU)
- **Package / Installed Version:** `me.weishu.kernelsu` — **`v3.3.1`** (`versionCode=32680`), `ksud 3.3.1 (uapi: 5)`, active KSU modules: `Kali-NetHunter-Ksu`, `meta-overlayfs`
- **Role:** Manages `su` root grants for ADB shell, NetHunter Terminal, Kali chroot, Stryker, and `insmod`/`rmmod` of our companion `.ko`.
- **Important Configuration Note (VFS / SuSFS):**
  - Keep **VFS hooks** and **SuSFS** **OFF**. Both require custom kernel-source patches compiled into `boot.img`, which is not applicable on a locked-bootloader stock GKI LKM temp-root setup and provides no benefit to Wi-Fi monitor mode or injection.
- **Persistence Strategy:** Because `/vendor_dlkm` and `/system` are read-only/verified, all custom binaries, `.ko` modules, and shims live strictly under:
  - `/data/adb/ksu/bin/` (Android root PATH)
  - `/data/local/nhsystem/` (persistent `.ko` storage + Kali chroot)
  - `/data/local/stryker/release/` (Stryker chroot)

---

## 3. Stage 2 — GKI `6.18.21` Kernel Build Environment (WSL Kali Linux)

To build loadable kernel modules (`.ko`) that match the device's exact `vermagic`, struct layouts, and ARM64 KCFI ABI:

1. **Extracted device config & stock driver:**
   - Pulled `/proc/config.gz` and `/vendor_dlkm/lib/modules/qca_cld3_fig_v2.ko` (`v5.2.1.173O`) via ADB.
2. **Prepared GKI `6.18.21` source tree in WSL (`$HOME/rm12_inject/`):**
   - Cloned/unpacked GKI `6.18.21` (`android17-6.18-lts`), referencing [Loukious/onyx-android17-6.18](https://github.com/Loukious/onyx-android17-6.18) for Android 17 `6.18` WLAN build conventions.
   - Installed AOSP Clang/LLVM (`LLVM=1 LLVM_IAS=1 CC=clang LD=ld.lld CROSS_COMPILE=aarch64-linux-gnu-`).
   - Ran `make O=out ARCH=arm64 LLVM=1 LLVM_IAS=1 modules_prepare` using the device's extracted `.config`.
   - *Note on BTF warning:* `Skipping BTF generation for rm12_mon_inject.ko due to unavailability of vmlinux` is expected and harmless because only `modules_prepare` (not a full `vmlinux` image) is built.

---

## 4. Stage 3 — Why Full Driver Replacement Failed & The Companion LKM Pivot

### 4.1 What We Tried First (Full `qca_cld3_fig_v2.ko` Rebuild — Abandoned)
We initially compiled a patched full `qca_cld3_fig_v2.inject.ko` from open-source Qualcomm `qcacld-3.0` / `qca-wifi-host-cmn` / `fw-api` (`5.2.1.154`), solving:
- Missing `dp_bn_rx.o` / `dp_bn_tx.o` in `Kbuild` and `qtime` → `qdf_get_log_timestamp()`.
- NULL pointer dereference in `dp_flush_monitor_rings()` during `mon-off`.
- Monitor TX queue never enabled (`netif_carrier_on()` + `netif_tx_start_all_queues()` in `__hdd_mon_open()`).
- Double-free and interrupt-context `qdf_mutex_acquire` panic in `hdd_mon_hard_start_xmit()` (moved TX to a process-context `work_struct`).

**Why we pivoted:** Stock `qca_cld3_fig_v2.ko` (`v5.2.1.173O`) had an updated HAL RX status ring enum (`WIFIRX_STATUS_BUFFER_DONE_E` mismatch 294 vs 326) and newer Android 17 Wi-Fi HAL hooks. Our `5.2.1.154` build produced `PASSIVE_RX=0` and broke managed Wi-Fi, whereas the untouched stock `5.2.1.173O` driver captured 500–2,100+ RX packets/2s in `con_mode=4` and ran 1200 Mbps WPA3-SAE in managed mode.

### 4.2 The Breakthrough: Companion LKM (`rm12_mon_inject.ko`, 383 KB)
Instead of replacing the 21 MB stock driver, we built a tiny companion module ([kernel/rm12_mon_inject.c](kernel/rm12_mon_inject.c), compiles in ~5 seconds) that hooks directly into the **untouched stock `qca_cld3_fig_v2.ko` (`v5.2.1.173O`)** and implements **Wael Hasnaoui's Hidden STA vdev bypass**:

1. **Qualcomm Wi-Fi 7 (`fig_v2`) Firmware Rule:**
   - Firmware silently drops `WMI_MGMT_TX_SEND_CMDID` frames submitted on `WMI_VDEV_TYPE_MONITOR` (`vdev_type=4`), regardless of band, channel, or MAC.
   - Firmware **permits** over-the-air RF TX on `WMI_VDEV_TYPE_STA` (`vdev_type=2`) once `VDEV_CREATE` + `PEER_CREATE` + `VDEV_START` + `VDEV_UP` complete.
   - Replies addressed to the Hidden STA vdev's own MAC (`02:11:22:33:44:66`) are consumed by firmware, while replies to any other/spoofed MAC (e.g., `aireplay-ng`'s MAC) arrive normally in monitor RX (`vdev 0`).
2. **Symbol Resolution & ARM64 KCFI Bypass (`__nocfi`):**
   - `rm12-wifi` resolves 18 stock `qca_cld3_fig_v2` symbols in a single `awk` pass over `/proc/kallsyms` (with `kptr_restrict=0`) and passes them as hex `charp` module parameters (`kstrtoul`).
   - All indirect calls into stock driver symbols are wrapped in `__nocfi` functions to satisfy ARM64 KCFI.
   - Avoided missing GKI `Module.symvers` exports (`register_kprobe`, `dev_get_by_name`, `param_ops_ulong`, `param_get_uint`) by using `for_each_netdev(&init_net, dev)` and custom `scnprintf` `module_param_cb` getters.
3. **WMI Handle & `v5.2.1.173O` Struct Alignment Fixes:**
   - `QDF_MODULE_ID_WMI(65)` returned `NULL` on `fig_v2`; switched to stock `lmac_get_wmi_unified_hdl(psoc)`.
   - Discovered an 8-byte struct shift in `vdev_start_params` on `v5.2.1.173O` (logged `freq=2`, `HE ops=6` in dmesg); added `u32 oper_rx_streams; u32 oper_tx_streams;` + `wmi_unified_vdev_up_send()` → immediately achieved **83/10 real over-the-air Probe Responses** and **`aireplay-ng -9` `Injection is working!`**.
4. **5 GHz `phy_mode` Fix:**
   - Initial builds passed `phy_mode = (freq >= 5000) ? 1 : 2`, which sent `WMI_HOST_MODE_11G (1)` for 5 GHz and wedged 5 GHz RX (`packets=0`).
   - Verified against `wmi_unified_param.h`: `WMI_HOST_MODE_11A = 0` (5 GHz) and `WMI_HOST_MODE_11G = 1` (2.4 GHz). Fixing `phy_mode = (freq >= 5000) ? 0 : 1` immediately restored 5 GHz RX (`692 pkts / 27 beacons / 5 APs`) and 2-way 5 GHz + cross-band 2.4 GHz injection (`Found 4 APs` on Ch 161, `Found 24 APs` on Ch 6).
5. **Process-Context TX, In-Kernel Live Channel Tracking, Tunable Guardrails & Post-OTA Safety:**
   - Raw radiotap-stripped frames are queued into a bounded process-context workqueue (`rm12_tx_work`, runtime-tunable via `/sys/module/rm12_mon_inject/parameters/tx_max_fps` 1–500, default `120`, 64-frame cap) and sent via `wlan_mgmt_txrx_mgmt_frame_tx` using monitor `vdev 0`'s `self_peer` (offset `0xc8` / `200` in `struct wlan_objmgr_vdev`) with `mp.vdev_id = 2`.
   - **In-kernel live frequency tracking:** Calls stock `wlan_get_operation_chan_freq(vdev 0)` directly inside `rm12_tx_worker` before every TX, automatically syncing `mp.chanfreq` and sysfs `tx_freq` even when tools hop channels over raw `nl80211` (verified by calling raw `/usr/sbin/iw dev wlan0 set freq 2437` bypassing the `iw` shim: `tx_freq` auto-tracked `5805 → 2437 MHz` and `aireplay-ng -9` found 27 APs with `tx_err=0`).
   - **Post-OTA pointer safety:** A `__nocfi` init check validates `vdev 0`'s `self_peer` kernel pointer (`rm12_kptr_valid`) before hooking so a future RedMagicOS driver OTA can never cause a crash.
   - **Per-boot symbol cache:** `rm12-wifi` caches the 19 resolved `/proc/kallsyms` addresses in `/dev/.rm12_syms.cache` keyed by `boot_id` + `qca_cld3_fig_v2` `.text` address (auto-invalidates on reboot or `rm12-wifi reset`).
   - Hooked `ndo_stop` and `ndo_open` with a `vdev_lock` mutex + 60 ms queue drain so `ip link set wlan0 down/up` bounces (e.g., from `hcxdumptool` / `wifite`) never cause use-after-free kernel panics.

---

## 5. Stage 4 — Operator Harness, Playbooks & Chroot Integration

### 5.1 `rfctl` (alias `rm12`) & `rm12-wifi` Operator Harness
- **`rm12-wifi`** ([scripts/rm12-wifi](scripts/rm12-wifi)): Single CLI handling `status`, `mon [ch|freq]`, `tune <ch|freq>`, `hop [2g|5g|all|ch,...] [dwell]`, `health`, `safety` (read-only AVB/RO-mount/dmesg/thermal integrity check), `managed`, and `reset`.
- **`rfctl`** ([scripts/rfctl](scripts/rfctl), with `rm12` symlink alias): Universal 1-word interactive menu installed in Android (`/data/adb/ksu/bin/rfctl`), Kali chroot (`/usr/local/bin/rfctl`), and Stryker chroot (`/usr/local/bin/rfctl`) providing 1-tap playbooks (Smart Passive Survey with Channel Density & Active-Client AP selection, Passive Spectrum Monitor, Channel-Locked Capture, Dual-Band TX/RX Self-Test, Auto Channel-Hopper, and `[h]` Device Integrity & Safety Check) with automatic monitor-mode detection (`ensure_mon`) and Android Wi-Fi restore on exit.

### 5.2 Solving the Chroot Managed-Wi-Fi Lockup (`nsenter`)
- **Problem:** On Android 17, toggling `cmd wifi set-wifi-enabled` as `uid=0` is ignored by `ClientModeManager`, and running it inside Kali/Stryker chroots failed silently because Debian `su` doesn't recognize Android UID `2000` and the chroot isn't in Android's mount namespace. Switching `con_mode` back to `0` without cycling `ClientModeManager` left Android Wi-Fi unable to scan.
- **Fix:** From inside Kali/Stryker chroots, `rm12-wifi` calls:
  ```sh
  nsenter -t 1 -m -r -S 2000 -G 2000 -- /system/bin/cmd wifi set-wifi-enabled disabled|enabled
  ```
  This enters PID 1's mount namespace (`-m`) and rootfs (`-r`) as Android `shell` (`uid=2000`, `gid=2000`) directly from any chroot, restoring Android Wi-Fi scanning and auto-reconnection in ~3 seconds.

### 5.3 Kali NetHunter & Stryker Chroot Shims
Installed identically into both `/data/local/nhsystem/kali-arm64/usr/local/bin/` and `/data/local/stryker/release/usr/local/bin/`:
- **`iw`**: Intercepts `iw dev wlan0 set channel/freq` and automatically syncs `/sys/module/rm12_mon_inject/parameters/tx_freq`.
- **`airmon-ng`**: Reports `Internal Qualcomm Wi-Fi 7 (qca_cld3_fig_v2 + rm12_mon_inject TX)` and avoids bouncing `wlan0` if already UP in monitor+TX mode.
- **`hcxdumptool`**: Passes `--help`/`-v` and external USB adapters (`wlan1`, etc.) through while failing fast on internal `wlan0` so `hcxdumptool` doesn't bounce `wlan0` down/up (stock `qca_cld3_fig_v2` returns `-EINVAL` on `ip link set wlan0 up` after a down-bounce in `con_mode=4`).
- **`mon-on` / `mon-off`**: Thin wrappers delegating to `rm12-wifi mon` / `rm12-wifi managed`.
- **Cached stock `.ko`:** Hardlinked `/data/local/nhsystem/qca_cld3_fig_v2.stock.ko` into both chroots' `/lib/modules/qca_cld3_fig_v2.ko` so `rm12-wifi reset` (menu option `9`) works seamlessly inside chroots even though `/vendor_dlkm` is not mounted there.

### 5.4 Scan → Select → Capture → Validate Workflow (`scan-aps` / `handshake` / `hs-check`)
Added a full WPA handshake workflow to `rm12-wifi`, modeled on **StrykerOSS** (`com.zalexdev.stryker` — root path: `con_mode=4` + `airodump-ng` + `aireplay-ng`, mass = `airodump` all-channel + `mdk4 <iface> d`) and **wifite2** (target table UX + the handshake validator), running entirely on the internal `qca_cld3_fig_v2 + rm12_mon_inject` radio:

- **`scan-aps`** — all-channel `airodump-ng` CSV parsed Android-side (`awk`) into a wifite-style table (`NUM / ESSID / CH / ENCR / PWR / CLIENTS`), ranked by **number of associated clients** (Station-section rows per AP BSSID), tie-broken by signal.
- **`handshake`** — interactive selection (`1` · `1,3,5` · `2-4` · `all`). Per target: lock `airodump` to the AP channel and loop short spaced `aireplay-ng -0` deauth bursts (`--ignore-negative-one`, ~5 s bursts with gaps, rotating associated clients + broadcast), exiting as soon as a handshake lands. `handshake all` = Stryker mass mode (all-channel `airodump` + `mdk4 d`) with a **live handshake counter**.
- **Handshake validator (wifite model)** — a capture counts as *usable* only if it holds a **crackable EAPOL pair (M1+M2 or M2+M3; M1+M3 alone is not)** or a PMKID for the target BSSID. `hcxpcapngtool`'s `22000` output (`WPA*0x*…*<bssid>`) is the authoritative gate, cross-checked by `tshark` (EAPOL message numbers), `cowpatty -c` and `aircrack-ng`. Validation runs **before** saving / advancing to the next target; usable captures are saved to `/sdcard/RM12/captured/hs_<essid>_<bssid>_<date>.cap` and auto-cracked against `/root/rockyou10k.txt` (or any `default_wordlist`). `hs-check <cap>` runs the same analysis/validation offline (wifite `--check` equivalent).

**Root-cause finding — flaky monitor-mode scanning is a dead-RX state, *not* the injector.** `airodump-ng` / `aireplay-ng` / `hcxdumptool` bounce `wlan0` down/up on start, and stock `qca_cld3_fig_v2` returns `-EINVAL` on `ip link set wlan0 up` after a down-bounce in `con_mode=4`, leaving the link UP+radiotap but with **RX dead** (airodump exits 0 with **0 APs**). An `ensure_mon` that trusts an "already UP" monitor can hand `airodump` that dead interface. **Fix:** force a clean driver reinit (`RM12_FORCE_REINIT=1` → `con_mode` cycle `0 → 4` + companion reload) before every scan/capture. Head-to-head test: fresh reinit with the injector **loaded** = **132 APs** across all channels; injector **unloaded** (no cycle) = **0 APs**. So the Hidden-STA injection vdev coexists fine with scanning (it *follows* monitor `vdev 0`'s channel via `wlan_get_operation_chan_freq`, it does not pin the radio) — the only requirement is a freshly-cycled RX path. Two back-to-back `scan-aps` runs post-fix returned 109 and 113 APs with populated client counts.

---

## 6. Tools, Repositories & Technical References

| Category | Tool / Source | Link / Notes |
| --- | --- | --- |
| **Hidden STA Bypass Research** | Wael Hasnaoui — *They said packet injection on qcacld-3.0 was impossible — I proved them wrong* | [Medium article](https://medium.com/h7w/they-said-packet-injection-on-qcacld-3-0-was-impossible-i-proved-them-wrong-588fa55ee702) |
| **Android 17 `6.18` WLAN Reference** | Loukious — `onyx-android17-6.18` | [GitHub](https://github.com/Loukious/onyx-android17-6.18) |
| **Temp Root Launchpad** | Shizuku | [RikkaApps/Shizuku](https://github.com/RikkaApps/Shizuku) |
| **Temp Root Exploit / Loader** | Shark-en (English fork of Shark) | [kpgc10kai/Shark-en](https://github.com/kpgc10kai/Shark-en) / [Yunnijian/Shark-Releases](https://github.com/Yunnijian/Shark-Releases) |
| **Root Manager** | KernelSU (`v3.3.1` LKM) | [tiann/KernelSU](https://github.com/tiann/KernelSU) |
| **Kernel & Driver Headers** | AOSP GKI `6.18.21`, Qualcomm `qcacld-3.0`, `qca-wifi-host-cmn`, `fw-api` | Used for `modules_prepare`, WMI `phy_mode` enums, and `vdev_start_params` struct layout |
| **Build Toolchain** | WSL2 Kali Linux + AOSP Clang/LLVM (`LLVM=1 LLVM_IAS=1 ld.lld`) | Compiles `rm12_mon_inject.ko` in ~5s |
| **Chroots & Testing Tools** | Kali NetHunter (`kali-arm64`), Stryker (`com.zalexdev.stryker`), `aircrack-ng` (`airodump-ng`, `aireplay-ng`), `iw`, `nsenter` | Dual-band RF validation & operator workflows |
| **Capture Workflow Model** | StrykerOSS (`com.zalexdev.stryker`) `wifi/Wifi.java` | Root `con_mode=4` + `airodump`/`aireplay`; mass `mdk4 <iface> d` |
| **Handshake Validator / UI Model** | wifite2 (`model/handshake.py`, `attack/wpa.py`) | Crackable EAPOL-pair check + target-table UX |
| **Handshake Validation Tools** | `hcxpcapngtool`, `tshark`, `cowpatty`, `wpaclean` (chroot) | `22000` crackable-pair gate + cross-checks |
