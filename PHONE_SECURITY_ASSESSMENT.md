# RedMagic 12 Pro (NX819J) — Temp-Root / KernelSU / Kali Chroot Assessment

**Device:** RedMagic 12 Pro, model NX819J, Android 17, kernel `6.18.21-android17-5` (GKI, 4K).
**Date:** 2026-12-08. **Method:** read-only inspection over ADB (`getprop`, mounts, KSU allowlist, dmesg, every auto-run script). No changes made during the assessment itself; the storage-wipe fix from earlier in the session is already applied.

---

## Executive summary

| Area | Rating | Note |
|---|---|---|
| Platform integrity (bootloader/verified boot) | **Good** | Locked BL, verified-boot `green`, verity `enforcing`, system/vendor read-only. A reboot always returns to verified stock firmware. |
| Brick risk | **Low** | Root is temporary/RAM-only; nothing persistent is written to boot/system. |
| Accidental file-wipe (the 2026-12-08 incident) | **Fixed, with one residual** | Root cause removed in all repo + on-device copies. Final safety now leans on NetHunter's own `bootkali_init`, which we don't control. |
| Root attack surface | **Elevated (by design)** | 12 packages hold root; wireless ADB had been enabled; SELinux is Permissive. |
| Operational stability | **Fair** | Live-patching the Wi-Fi driver can panic the kernel (watchdog bites seen in logs); no crashdump inhibitor on this device. |

---

## Part 1 — "Never wipe files by accident again"

### What actually happened (root cause)
NetHunter's `bootkali_init` contains, in `f_mount_sdcard()`:

```sh
f_mount_sdcard() {
    if [ -d "$MNT/sdcard" ]; then
        $BUSYBOX mountpoint -q "$MNT/sdcard" && return 0   # mounted → safe, stop here
        rm -rf "$MNT/sdcard"                               # NOT a mountpoint → delete it
    fi
    mkdir -p "$MNT/sdcard"; ...                            # then (re)bind
```

The old `rm12-wifi` / `rm12-init` "storage heal" bind-mounted **raw `/data/media/0`** onto `…/kali-arm64/sdcard`. Because that bind lives on the **same filesystem** as `/data/local`, `mountpoint -q` (an `st_dev` comparison) could not see it as a mount. So `bootkali_init` concluded "not mounted", ran `rm -rf` straight through the bind, and deleted all of internal storage.

### Fix status (done)
- `heal_chroot_storage()` in `rm12-wifi` and the heal loop in `rm12-init` now bind the **FUSE view `/storage/emulated/0`** (distinct `st_dev` → always detectable), leave healthy mounts untouched, and unmount anything that still looks like a same-device bind rather than leaving a trap.
- Patched everywhere it lived: KSU module `payload/` (re-synced at every boot), `/data/adb/ksu/bin`, both chroots' `/usr/local/bin`, `rm12-rollback`, and `backups/stable`. Verified no on-device copy and no file in the rebuilt release zip binds raw `/data/media/0`.
- Reproduced on-device: with a deliberately re-created raw bind, `mountpoint -q` returned false (the trap); after the fix the mount is detectable and `bootkali_init` returns early instead of deleting.

### Residual risk
The deletion engine (`rm -rf`) still lives in NetHunter's `bootkali_init`, which is **not in your repo** and is re-linked at every boot by the `Kali-NetHunter-Ksu` module. Our fix removes the *trigger*, but safety now depends on NetHunter's `mountpoint -q` always detecting our mount. A NetHunter update could change that script.

### Hardening recommendations (belt-and-suspenders), strongest first
1. **Neutralize the deletion itself.** Add a guard so the `rm -rf` refuses to run on a directory that contains real user data. Drop-in replacement for the dangerous line:
   ```sh
   # refuse to delete if it looks like real storage, not an empty placeholder
   if [ -e "$MNT/sdcard/Android" ] || [ -e "$MNT/sdcard/DCIM" ] || [ -e "$MNT/sdcard/Download" ]; then
       log -t bklog "f_mount_sdcard: refusing rm -rf on populated sdcard"
   else
       rm -rf "$MNT/sdcard"
   fi
   ```
   Caveat: this edits a NetHunter-owned file and is overwritten on NetHunter update — re-apply after updates (or carry it as a patch in your repo).
2. **Never bind a same-filesystem path into a chroot mountpoint.** Enforced in the fixed scripts; keep it as a rule for any future mount code. A mount is healthy only when its `st_dev` differs from its parent's.
3. **Keep the fixed `backups/stable` snapshot** so `rm12-rollback` can't reintroduce the old logic. (Done — snapshot patched.) Note `rm12-rollback` still re-mounts only when the dir is *missing*, not when it's a bad same-device bind; it now uses the safe source, so the catastrophic path is gone, but consider aligning its heal logic with `rm12-init`'s stricter check.
4. **A full capture is one reboot away.** Because root/mounts are rebuilt each boot, if anything ever looks wrong with storage, power-cycle before running capture tooling rather than "healing" a live mount.

No other auto-run script on the device contains a destructive command against user storage. The only other `rm -rf`s are in the manual `rm12-rollback` (fixed, path-guarded module/chroot cleanup) and normal cache/tmp cleanup.

---

## Part 2 — Temp-root → KernelSU → Kali chroot stack

### Root mechanism (temp root)
- **KernelSU** is active in-kernel (dmesg shows `KernelSU: handle_setresuid` / `hook_manager`), manager `me.weishu.kernelsu`, `ksud 3.3.1`.
- **But `/sys/kernel/ksu` is absent and the bootloader is locked with verified-boot `green`** — i.e. the kernel is **stock, unpatched**. This is therefore **exploit-based temporary root** (the "Shark/KTY" app `com.shark.kty` + `moe.shizuku` as trigger), not a permanent kernel-integrated KernelSU.
- **Implication:** root does **not** survive a reboot. After every full reboot you must re-trigger it (Shizuku → Shark). This is a good thing for brick/safety — nothing permanent is written — but it means the whole stack (modules, chroot mounts, Wi-Fi shims) is rebuilt from scratch each boot by the module `service.sh` scripts.

### What runs as root automatically at boot
1. **`meta-overlayfs`** — KernelSU OverlayFS metamodule (infrastructure, benign).
2. **`Kali-NetHunter-Ksu`** — `post-fs-data.sh` wires up `busybox_nh`; `service.sh` waits for boot, symlinks the `bootkali*`/`killkali` scripts into `$MODDIR/system/bin`, and grants NetHunter location/storage permissions. Benign, but this is what installs the `bootkali_init` that performed the wipe.
3. **`rm12_wifi7_rfctl`** — `service.sh`: `sleep 5` → `sync_payload.sh` (re-copies all your scripts/.ko into `ksu/bin` and both chroots) → launches `rm12-mon-watchdog` in the background.
   - **Good:** it explicitly does **not** force monitor mode / injection at boot. Stock Wi-Fi comes up normal.
   - The background `rm12-mon-watchdog` runs continuously but its config is `ENABLED=0`; it only reads state every 30 s and does not transmit or touch files.

### Kali chroot
- Started on demand by `bootkali_init` (not at boot). Mounts `/dev`, `/dev/pts`, `/dev/shm`, `/proc`, `/sys`, `/system` (bind), `/dev/binderfs`, and `/sdcard`.
- `/sdcard` is the mount that caused the incident — now bound via the FUSE view and detectable.
- Chroot has full `/system` and `/dev` access and runs with SELinux Permissive, so it is effectively fully privileged on the device.

### Findings / risks (not brick, but real)
- **F-1 — Large root allowlist (12 packages).** Root is granted to: `com.android.shell` (⇒ **anyone with ADB gets root**), `com.termux`, `com.offsec.nethunter` (+ `kex`, `nhterm`, `store`, `store.privileged`), `nethunter.root`, `com.hijacker`, `com.zalexdev.stryker`, and your own `com.rm12.artex` / `com.rm12.rftile`. Each is full-device attack surface; `com.hijacker` and `com.zalexdev.stryker` are third-party pentest apps with root.
- **F-2 — SELinux Permissive.** `setenforce 0` at boot removes a major containment layer; any compromised root app has free rein. Verified-boot being `green` does not help here — enforcement is dropped at runtime.
- **F-3 — ADB trust is broad, but the transport is the safe mode.** The device uses Android 11+ **Wireless debugging** (`adb_wifi_enabled=1`, random port `45565`, pairing-gated) — **not** legacy `adb tcpip 5555` (both `*.adb.tcp.port` props are empty). This mode is required for the Shizuku→Shark temp-root flow and is acceptable to leave in use. The real exposure is **8 authorized ADB keys** in `/data/misc/adb/adb_keys`: combined with F-1 (`com.android.shell` holds root), any of those 8 machines reachable on the LAN can connect and get root with no prompt. Also note root activation only needs ADB for a few seconds at boot — once Shark loads KernelSU into the kernel, root is independent of Shizuku/ADB.
- **F-4 — Live kernel-memory patching.** `rm12_mon_inject.ko` is `insmod`-ed with **hardcoded kernel symbol addresses** resolved per-boot (`s_vdev_up=…`, etc.). If those ever go stale (kernel/firmware change, a slipped OTA), loading it can panic the WLAN subsystem or the kernel. Logs already show QCOM watchdog bites. Recoverable (reboot), but can drop data in flight.
- **F-5 — No crashdump inhibitor on this device.** Unlike the OnePlus plan, there's no `01-disable-crashdump.sh` here, so a hard panic could sit at a Qualcomm crashdump screen until a force-reboot rather than rebooting cleanly.
- **F-6 — OTA blocker is the main brick defense.** `rm12-wifi ota block` disables ZTE/RedMagic FOTA. Keep it on: a system OTA applied to this modified, Permissive, exploit-rooted state on a locked bootloader is the realistic brick path.

### Recommendations (prioritized)
1. **Trim the root allowlist** to only what you actively use; in particular reconsider standing root for `com.android.shell`, `com.hijacker`, and `com.zalexdev.stryker`. Review it in the KernelSU manager.
2. **Prune authorized ADB keys** (`/data/misc/adb/adb_keys`, currently 8) to only machines you use — delete the file to force re-pairing, or trim to recognized keys. Keep using Wireless debugging (the safe, pairing-gated mode), but **turn it off after Shizuku has started each boot** — temp root survives, and the exposure window shrinks from always-on to a few seconds at boot.
3. **Leave the OTA blocker on** and never accept a system update while modified. Re-check with `rm12-wifi ota status`.
4. **Consider the `bootkali_init` guard (Part 1 #1)** as a hard stop against any future storage-wipe, independent of mount detection.
5. **Add a crashdump→clean-reboot inhibitor** if you want panics to self-recover instead of hanging (port the OnePlus `01-disable-crashdump.sh` approach).
6. **Treat Permissive SELinux as a deliberate, risky choice.** If any of the root-granted third-party apps is ever updated from an untrusted source, it has unrestricted device access. Install those only from sources you trust.

---

---

## Addendum (2026-12-08) — delete-proofing applied + monitor/TX stress test

### Delete-proofing (done, verified)
Two independent layers now protect internal storage, so an accidental wipe needs *both* to fail:
1. **Mount fix** — heal code binds the FUSE view (`/storage/emulated/0`), which `bootkali_init`'s `mountpoint -q` always detects, so it returns before the delete.
2. **Data-aware guard** — `bootkali_init`'s `rm -rf "$MNT/sdcard"` is rewritten to refuse deletion when the target holds real data (`Android`/`DCIM`/`Download`/`Documents`), logging `[rm12-guard] refusing rm -rf on populated sdcard` instead. Empty placeholders are still cleaned, so normal chroot startup is unaffected.

The guard is re-applied idempotently at **every boot** by the `rm12_wifi7_rfctl` module's `sync_payload.sh`, so it survives NetHunter updates that rewrite `bootkali_init`. A backup of the original is kept at `bootkali_init.rm12bak`. Verified on-device: empty placeholder → deleted (correct); populated sdcard → refused, data intact.

### Monitor/TX stress test (done)
Driven through the real `rm12-wifi mon` path on ch36 (5180 MHz, clear of the user's networks); restored to managed after each run.

| Condition | Result |
|---|---|
| Load / unload / 60 s idle | Stable; **0 frames TX at idle** (lazy — only transmits when an injection tool drives it); no thermal rise; no memory leak; clean reconnect |
| Sustained inject @ cap 120 fps (mdk4, 10 s) | Exactly **120 fps, 0 TX errors**, ~3.6% of one core, 29.0 °C flat |
| Sustained inject @ cap 60 fps | Exactly **60 fps, 0 TX errors**, ~2.8%, 29.0 °C flat |
| Kernel errors (oops/panic/watchdog/SSR) under load | **0** |

**Conclusion:** the transmit path is already efficient and stable — `tx_max_fps` is an *exact* hard throttle (rate == cap), cost scales ~linearly at ~0.03% CPU per fps, and idle draws nothing. No hot-path inefficiency to fix from userspace.

### Efficiency change applied
Exposed the injection-rate cap as a control instead of a fixed `120`:
- `rm12-wifi mon [auto|ch|freq] [fps]` — optional per-session cap.
- `rm12-wifi tx-rate <1-1000>` — adjust live (and show current with no arg).
- Default via `RM12_TX_FPS` env or `120`.
This lets you trade CPU for injection throughput deliberately (e.g. raise for fast handshake/deauth work, lower to minimise airtime/power). Verified on-device.

**Out of scope here (needs the kernel build env, not this repo):** deeper per-frame `.ko` optimisation (nbuf reuse, TX-completion batching) would require the `rm12_mon_inject` C source under your WSL/Kali build tree. The measured cost is already low enough that this is optional.

---

*Scope note:* this assessment covers configuration and scripts, read-only. It is not a malware scan of the installed APKs or a review of the custom `.ko` source. No regressions were introduced by the assessment. File created locally for your reference; **not committed**.
