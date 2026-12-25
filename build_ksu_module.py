#!/usr/bin/env python3
"""
Build a drop-in KernelSU / Magisk module ZIP for RedMagic 12 Pro (SM8975 / Android 17)
internal Wi-Fi 7 monitor + TX suite (rfctl + rm12_mon_inject.ko + Kali/Stryker shims +
external USB adapter bring-up + guided handshake hunt workflow).

Output: releases/rm12_wifi7_rfctl-v1.1.zip, plus releases/SHA256SUMS covering every
.zip/.apk in releases/ — upload SHA256SUMS as its own asset on the GitHub Release so
installers can verify the zip before loading a kernel module from it.
"""
import hashlib
import os
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
PREBUILT_KO = os.path.join(HERE, "prebuilt", "rm12_mon_inject.ko")
PREBUILT_EXT80211 = os.path.join(HERE, "prebuilt", "ext80211")
SCRIPTS_DIR = os.path.join(HERE, "scripts")
RELEASES_DIR = os.path.join(HERE, "releases")
OUT_ZIP = os.path.join(RELEASES_DIR, "rm12_wifi7_rfctl-v1.1.4.zip")
SHA256SUMS = os.path.join(RELEASES_DIR, "SHA256SUMS")

# External USB adapter driver stacks + firmware, prebuilt for the exact GKI kernel
# build this repo targets (see README "Tested Environment"). Bundled so rm12-usbwifi
# works with no on-device build step. Staged by rm12-sync-payload into
# /data/local/nhsystem/ext80211/{mt76,ath9k,rtl} and /data/local/nh_firmware.
EXT80211_MODULES = {
    "mt76": ["mt76.ko", "mt76-usb.ko", "mt76x02-lib.ko", "mt76x02-usb.ko", "mt76x2-common.ko", "mt76x2u.ko"],
    "ath9k": ["ath.ko", "ath9k_common.ko", "ath9k_htc.ko", "ath9k_hw.ko"],
    "rtl": ["88XXau.ko"],
}
EXT80211_FIRMWARE = ["mt7662.bin", "mt7662_rom_patch.bin", "htc_9271.fw"]

MODULE_PROP = """id=rm12_wifi7_rfctl
name=RedMagic 12 Pro Wi-Fi 7 Monitor+TX Suite (rfctl)
version=v1.1.4
versionCode=114
author=VV-B0Y
description=Companion LKM (rm12_mon_inject.ko) for stock qca_cld3_fig_v2 + rfctl/rm12-wifi/rm12-wifite playbooks + Kali/Stryker shims + external USB adapter (MT7612U/AR9271/RTL8812AU) bring-up (locked-BL temp-root safe, RAM-only).
"""

UPDATE_BINARY = """#!/sbin/sh
#################
# Initialization
#################
umask 022
ui_print() { echo "$1"; }
OUTFD=$2
ZIPFILE=$3
. /data/adb/magisk/util_functions.sh 2>/dev/null || true
exit 0
"""

UPDATER_SCRIPT = "#MAGISK\n"


CUSTOMIZE_SH = r"""#!/system/bin/sh
ui_print "================================================"
ui_print "  RedMagic 12 Pro Wi-Fi 7 Monitor+TX Suite"
ui_print "  rfctl v1.1.4 (RAM-only companion LKM)"
ui_print "================================================"
ui_print "- Kernel: $(uname -r)"
ui_print "- Installing companion LKM + rfctl + chroot shims..."
chmod 755 "$MODPATH/sync_payload.sh" "$MODPATH/service.sh" "$MODPATH/action.sh" "$MODPATH/uninstall.sh"
MODDIR="$MODPATH" sh "$MODPATH/sync_payload.sh"
ui_print "- Installed to /data/adb/ksu/bin/rfctl (alias: rm12)"
[ -d /data/local/nhsystem/kali-arm64/usr/local/bin ] && ui_print "- Synced to Kali NetHunter chroot"
[ -d /data/local/stryker/release/usr/local/bin ] && ui_print "- Synced to Stryker chroot"
ui_print "- Done! Tap Action button or run 'rfctl' in terminal."
"""

SERVICE_SH = r"""#!/system/bin/sh
# Runs when KSU mounts modules (on temp-root grant): re-sync shims/.ko across chroots,
# then run the modern bring-up (rm12-init: safe mount heal, OTA re-block, rm12-watchdog
# off). Does NOT force monitor mode on boot. Monitor->managed restore is handled
# per-capture by the Stryker-scoped rm12-stryker-restore-watch, not a global watchdog.
MODDIR="${0%/*}"
sleep 5
MODDIR="$MODDIR" sh "$MODDIR/sync_payload.sh" >/dev/null 2>&1 || true
[ -x /data/adb/ksu/bin/rm12-init ] && /data/adb/ksu/bin/rm12-init </dev/null >/dev/null 2>&1 || true
"""

ACTION_SH = r"""#!/system/bin/sh
# KernelSU Manager Action (▶) button: run read-only device safety + radio status check
MODDIR="${0%/*}"
MODDIR="$MODDIR" sh "$MODDIR/sync_payload.sh" >/dev/null 2>&1 || true
/data/adb/ksu/bin/rfctl safety
echo ""
/data/adb/ksu/bin/rfctl status
"""

UNINSTALL_SH = r"""#!/system/bin/sh
# Derives the files-to-remove lists straight from sync_payload.sh's HOST_MANAGED /
# CHROOT_MANAGED (shipped alongside this script in the same module dir) instead of a
# separately hand-maintained copy -- the two drifted apart once already (missed
# rm12-mon-watchdog on host, iw/airmon-ng/hcxdumptool in both chroots), so this file
# is no longer a source of truth of its own.
MODDIR="${0%/*}"
rmmod rm12_mon_inject >/dev/null 2>&1 || true

HOST_MANAGED="$(sed -n 's/^HOST_MANAGED="\(.*\)"$/\1/p' "$MODDIR/sync_payload.sh" 2>/dev/null)"
CHROOT_MANAGED="$(sed -n 's/^CHROOT_MANAGED="\(.*\)"$/\1/p' "$MODDIR/sync_payload.sh" 2>/dev/null)"
# Fallback if sync_payload.sh is somehow missing/unreadable at uninstall time: this
# must stay a superset of every name either list has ever contained.
: "${HOST_MANAGED:=rm12-wifi rfctl mon-on mon-off rm12-mon-watchdog rm12-watchdog rm12-init rm12-stryker-prefs rm12-usbwifi rf-triage rm12}"
: "${CHROOT_MANAGED:=rm12-wifi rfctl mon-on mon-off iw airmon-ng hcxdumptool airodump-ng aireplay-ng wifite rm12-watchdog rm12-init rm12-stryker-restore-watch rm12}"

for f in $HOST_MANAGED; do rm -f "/data/adb/ksu/bin/$f"; done
rm -f /data/adb/ksu/bin/.rm12-manifest
rm -f /data/local/nhsystem/rm12_mon_inject.ko /dev/.rm12_syms.cache
for root in /data/local/nhsystem/kali-arm64 /data/local/stryker/release; do
    [ -d "$root/usr/local/bin" ] || continue
    for f in $CHROOT_MANAGED; do rm -f "$root/usr/local/bin/$f"; done
    rm -f "$root/usr/local/bin/.rm12-manifest" "$root/usr/local/bin/rm12-stryker-restore-watch"
    rm -f "$root/lib/modules/rm12_mon_inject.ko" "$root/usr/lib/modules/rm12_mon_inject.ko"
done
"""

PAYLOAD_SCRIPTS = ["rfctl", "rm12-wifi", "rm12-wifite", "rm12-auto", "rm12-usbwifi", "mon-on", "mon-off", "iw", "airmon-ng", "hcxdumptool", "airodump-ng", "aireplay-ng", "wifite", "rm12-mon-watchdog", "rm12-watchdog", "rm12-init", "rm12-stryker-restore-watch", "rm12-stryker-prefs", "rf-triage", "wifite-handshake-patch.py"]


def add_text(zf, arcname, text, mode=0o755):
    zi = zipfile.ZipInfo(arcname)
    zi.compress_type = zipfile.ZIP_DEFLATED
    zi.external_attr = (mode & 0xFFFF) << 16
    zf.writestr(zi, text.replace("\r\n", "\n").encode("utf-8"))


def add_file(zf, arcname, path, mode=0o755):
    zi = zipfile.ZipInfo(arcname)
    zi.compress_type = zipfile.ZIP_DEFLATED
    zi.external_attr = (mode & 0xFFFF) << 16
    with open(path, "rb") as f:
        data = f.read()
    if mode == 0o755:
        data = data.replace(b"\r\n", b"\n")
    zf.writestr(zi, data)


EMITTABLE = {
    "module.prop": MODULE_PROP,
    "customize.sh": CUSTOMIZE_SH,
    "service.sh": SERVICE_SH,
    "action.sh": ACTION_SH,
    "uninstall.sh": UNINSTALL_SH,
}


def main():
    import sys
    if len(sys.argv) >= 3 and sys.argv[1] == "--emit":
        name = sys.argv[2]
        if name not in EMITTABLE:
            raise SystemExit(f"--emit: unknown target {name!r} (choices: {', '.join(sorted(EMITTABLE))})")
        # Write UTF-8 bytes directly: emitted scripts may hold non-ASCII (e.g. the
        # Action-button glyph) that a cp1252 stdout on Windows cannot encode.
        sys.stdout.buffer.write(EMITTABLE[name].encode("utf-8"))
        return

    os.makedirs(RELEASES_DIR, exist_ok=True)
    if not os.path.isfile(PREBUILT_KO):
        raise SystemExit(f"Missing {PREBUILT_KO}")

    with zipfile.ZipFile(OUT_ZIP, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        add_text(zf, "module.prop", MODULE_PROP, 0o644)
        add_text(zf, "META-INF/com/google/android/update-binary", UPDATE_BINARY, 0o755)
        add_text(zf, "META-INF/com/google/android/updater-script", UPDATER_SCRIPT, 0o644)
        add_text(zf, "customize.sh", CUSTOMIZE_SH, 0o755)
        add_file(zf, "sync_payload.sh", os.path.join(SCRIPTS_DIR, "rm12-sync-payload"), 0o755)
        add_text(zf, "service.sh", SERVICE_SH, 0o755)
        add_text(zf, "action.sh", ACTION_SH, 0o755)
        add_text(zf, "uninstall.sh", UNINSTALL_SH, 0o755)
        add_file(zf, "payload/rm12_mon_inject.ko", PREBUILT_KO, 0o644)
        for fn in PAYLOAD_SCRIPTS:
            add_file(zf, f"payload/{fn}", os.path.join(SCRIPTS_DIR, fn), 0o755)
        for sub, kos in EXT80211_MODULES.items():
            for ko in kos:
                src = os.path.join(PREBUILT_EXT80211, sub, ko)
                if os.path.isfile(src):
                    add_file(zf, f"payload/ext80211/{sub}/{ko}", src, 0o644)
        for fw in EXT80211_FIRMWARE:
            src = os.path.join(PREBUILT_EXT80211, "firmware", fw)
            if os.path.isfile(src):
                add_file(zf, f"payload/firmware/{fw}", src, 0o644)

    print(f"[OK] Built {OUT_ZIP} ({os.path.getsize(OUT_ZIP):,} bytes)")
    with zipfile.ZipFile(OUT_ZIP, "r") as zf:
        for info in zf.infolist():
            print(f"  {info.filename:<45} {info.file_size:>8} bytes")

    write_sha256sums()


def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def write_sha256sums():
    """Write releases/SHA256SUMS covering every asset meant to be uploaded to a
    GitHub Release (the KSU module zip + the RF-tile APK, if present). Upload this
    file alongside the zip/apk as its own release asset so installers can verify
    what they downloaded before `insmod`-ing a kernel module into their phone."""
    assets = sorted(
        fn for fn in os.listdir(RELEASES_DIR)
        if fn.endswith((".zip", ".apk")) and os.path.isfile(os.path.join(RELEASES_DIR, fn))
    )
    if not assets:
        return
    lines = [f"{sha256_of(os.path.join(RELEASES_DIR, fn))}  {fn}" for fn in assets]
    with open(SHA256SUMS, "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"[OK] Wrote {SHA256SUMS}")
    for line in lines:
        print(f"  {line}")


if __name__ == "__main__":
    main()
