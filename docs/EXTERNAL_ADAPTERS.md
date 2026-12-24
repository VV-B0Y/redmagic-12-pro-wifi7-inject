# External USB Wi-Fi Adapters on the RedMagic 12 Pro (GKI 6.18)

Companion out-of-tree drivers for USB Wi-Fi dongles, built against the stock GKI
`6.18.21-android17-5` kernel and loaded alongside the internal qca_cld3 radio (`wlan0`).
The first two are **mac80211 softmac** drivers (mac80211 does the cfg80211 glue; the driver
only implements the stable `ieee80211_ops`). The RTL8812AU `88XXau` is a **vendor FullMAC**
driver (aircrack-ng fork) that implements the `cfg80211_ops` itself, so it had to be ported
to this kernel's cfg80211 6.18 ABI (see gotcha 7). All three give **monitor + injection**
once up (`iw dev wlanN set type monitor`); the new interface is the next free `wlanN`.
All three ship **prebuilt** in the v1.1+ KSU module zip — no on-device build required on
the exact tested kernel build.

| Adapter | Chip    | Driver     | Status |
|---------|---------|------------|--------|
| MT7612U | MT7612U | `mt76x2u`  | ✅ built, loads, monitor RX + injection TX proven on own AP |
| AR9271  | AR9271  | `ath9k_htc`| ✅ built, loads clean (0 unresolved syms); live RX/TX pending dongle swap |
| RTL8812AU | RTL8812AU | `88XXau` | ✅ built + staged; loads clean on the live kernel (insmod OK, 0 unknown-symbol/vermagic errors; CRCs 31/31); live RX/TX pending dongle swap |

Only one dongle fits the single USB-C OTG port at a time.

## Bring-up (on device, as root)

```
rm12-usbwifi up            # auto-detect the plugged adapter and bring up the new wlanN
rm12-usbwifi up mt76       # force the MT7612U stack
rm12-usbwifi up ath9k      # force the AR9271 stack
rm12-usbwifi up rtl        # force the RTL8812AU stack
rm12-usbwifi status        # USB IDs, loaded modules, wlanN, firmware path
rm12-usbwifi down          # unload all external stacks + release the OTG wakelock
```

`rm12-usbwifi up` applies the USB power-management fixes the OTG port needs (see below),
points the firmware loader at the staged dir, mode-switches the MT7612U if it is still in
CD-ROM mode, loads the stack in dependency order, and reports the new interface. It is
idempotent and best-effort — safe to re-run.

After bring-up, go monitor + inject the usual way, e.g. `iw dev wlanN set type monitor`
(`wlan1` on its own, or `wlan2` alongside another external adapter). The `88XXau` FullMAC
driver also honours `iw ... set monitor` / `airmon-ng` the same way.

## Staging (persistent, survives reboot)

As of v1.1, these `.ko` + firmware are **prebuilt and bundled in the KSU module zip**
(`prebuilt/ext80211/`, built against the exact kernel in the README's "Tested Environment")
— `rm12-sync-payload` stages them automatically on install, same as `rm12_mon_inject.ko`.
No on-device build is needed unless your kernel build string differs (see below). The
`.ko` + firmware land at:

```
/data/local/nhsystem/ext80211/mt76/*.ko     # 6 modules: mt76 mt76-usb mt76x02-lib
                                             #   mt76x02-usb mt76x2-common mt76x2u
/data/local/nhsystem/ext80211/ath9k/*.ko     # 4 modules: ath ath9k_hw ath9k_common ath9k_htc
/data/local/nhsystem/ext80211/rtl/88XXau.ko  # 1 module (FullMAC); firmware embedded in the .ko
/data/local/nh_firmware/mt7662.bin           # MT7612U firmware
/data/local/nh_firmware/mt7662_rom_patch.bin
/data/local/nh_firmware/htc_9271.fw          # AR9271 firmware
```

**If your kernel build string (`uname -r`) doesn't match the one in the README**, the
prebuilt `.ko` will fail to `insmod` (vermagic mismatch — a safe, loud failure, not a
wedge). Rebuild them yourself with `kernel/build_mt76.sh`, `kernel/build_ath9k.sh` and
`kernel/build_rtl.sh` against your own kernel source/headers, then re-stage with:

```
adb push <built .ko> /data/local/tmp/ && \
adb shell su -c 'mkdir -p /data/local/nhsystem/ext80211/{mt76,ath9k,rtl} && cp /data/local/tmp/*.ko ...'
```

## USB power-management (the OTG port drops the dongle without this)

Per-**port**, not per-driver — shared by every external adapter. `rm12-usbwifi up` applies
all of these:

- `echo -1 > /sys/module/usbcore/parameters/autosuspend`
- `echo rm12_otg > /sys/power/wake_lock`
- `svc power stayon true`
- `echo on > /sys/bus/platform/devices/a600000.ssusb/power/control`
- per-device `echo on > <dev>/power/control`, `echo -1 > <dev>/power/autosuspend_delay_ms`

## GKI 6.18 build gotchas (recorded for re-builds / new adapters)

These are what made the softmac drivers link against *this* kernel. Full detail in the
build scripts and the shared build note.

1. **Vendor 80211 ABI.** This GKI base config has `# CONFIG_CFG80211 is not set`; the live
   `cfg80211.ko`/`mac80211.ko` are **vendor out-of-tree** modules in `/vendor_dlkm/`.
   External drivers must link against the already-loaded vendor ABI → verify import CRCs
   against the vendor modules (0 mismatches) before trusting a build.
2. **vermagic.** Build vermagic must match the vendor modules' looser
   `6.18.21-android17-5-maybe-dirty-4k` form (the GKI gate checks the looser form).
3. **ath9k `select MAC80211_LEDS`.** The vendor mac80211 lacks the LED-trigger exports, and
   a Kconfig `select` can't be beaten by `scripts/config -d` — remove the two `select
   MAC80211_LEDS` lines from `drivers/net/wireless/ath/ath9k/Kconfig`, then disable it.
   (`kernel/build_ath9k.sh` does this idempotently.)
4. **Unexported USB/rfkill symbols.** `usb_interrupt_msg` → `usb_bulk_msg` (same sig, the
   latter is exported); `usb_get_urb` → `kref_get`; patch out `wiphy_rfkill_stop_polling`.
5. **`make M=` won't recompile on a config-only change.** After any autoconf.h change,
   `make M=... clean` first or you ship a byte-identical, still-broken `.ko`
   (`kernel/rebuild_ath_clean.sh`).
6. **WSL quoting.** Inside `wsl.exe -- bash -lc '...'`, multi-line var assignments null out
   and the Windows PATH's `(x86)` parens break the parse; quoted `|`/`\|` get mangled.
   Write a script FILE and run `wsl.exe -- bash /mnt/c/.../script.sh`.
7. **FullMAC `cfg80211_ops` ABI drift (RTL8812AU only).** Unlike the softmac drivers, the
   vendor `88XXau` reimplements ~15 `cfg80211_ops` whose prototypes changed in the
   backported-6.19 cfg80211 this kernel ships. Each must be ported or modpost/CRCs are
   fine but it won't *build*. The aircrack fork gates these arms on `LINUX_VERSION_CODE`,
   but `os_dep/linux/ioctl_cfg80211.c` **pins** `#undef LINUX_VERSION_CODE` /
   `#define LINUX_VERSION_CODE KERNEL_VERSION(6, 9, 0)` near the top — bump that pin to
   `(6, 18, 0)` first (one sed) so the `>=6.13`/`>=6.14` arms actually compile. Prototypes
   that moved: key/station ops take `struct wireless_dev*` not `net_device*` (add
   `ndev = wdev->netdev;`); `set_wiphy_params`/`set_tx_power`/`get_tx_power` gain an
   `int radio_idx`; `change_beacon` takes `cfg80211_ap_update*`; `set_monitor_channel` gains
   a `net_device*`; `remain_on_channel` gains `const u8 *rx_addr`; `cfg80211_ch_switch*_notify`
   arg counts changed; `cfg80211_new_sta`/`del_sta` take `wireless_dev*` (pass
   `ndev->ieee80211_ptr`). Also `usb_driver.drvwrap` was removed in 6.4 (`usb_intf.c`).
   `kernel/build_rtl.sh` applies the full patch set; verify as for the softmac drivers
   (vermagic + import CRCs against the vendor 80211 modules + `nm -u` vs device kallsyms).
