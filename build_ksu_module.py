#!/usr/bin/env python3
"""
Build a drop-in KernelSU / Magisk module ZIP for RedMagic 12 Pro (SM8975 / Android 17)
internal Wi-Fi 7 monitor + TX suite (rfctl + rm12_mon_inject.ko + Kali/Stryker shims).

Output: releases/rm12_wifi7_rfctl-v1.0.zip
"""
import os
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
PREBUILT_KO = os.path.join(HERE, "prebuilt", "rm12_mon_inject.ko")
SCRIPTS_DIR = os.path.join(HERE, "scripts")
RELEASES_DIR = os.path.join(HERE, "releases")
OUT_ZIP = os.path.join(RELEASES_DIR, "rm12_wifi7_rfctl-v1.0.zip")

MODULE_PROP = """id=rm12_wifi7_rfctl
name=RedMagic 12 Pro Wi-Fi 7 Monitor+TX Suite (rfctl)
version=v1.0
versionCode=100
author=VV-B0Y
description=Companion LKM (rm12_mon_inject.ko) for stock qca_cld3_fig_v2 + rfctl/rm12-wifi playbooks + Kali/Stryker shims (locked-BL temp-root safe, RAM-only).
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

SYNC_PAYLOAD_SH = r"""#!/system/bin/sh
# Shared payload sync for RedMagic 12 Pro Wi-Fi 7 Monitor+TX Suite (rfctl)
MODDIR="${MODDIR:-$(cd "$(dirname "$0")" && pwd)}"
PAYLOAD="$MODDIR/payload"
KALI="/data/local/nhsystem/kali-arm64"
STRYKER="/data/local/stryker/release"

mkdir -p /data/local/nhsystem /data/adb/ksu/bin

# 1. Install companion kernel module (loaded on-demand in RAM via insmod)
if [ -f "$PAYLOAD/rm12_mon_inject.ko" ]; then
    cp -f "$PAYLOAD/rm12_mon_inject.ko" /data/local/nhsystem/rm12_mon_inject.ko
    chmod 644 /data/local/nhsystem/rm12_mon_inject.ko
fi

# 2. Cache stock qca_cld3_fig_v2.ko so `rfctl reset` works cleanly from chroots
if [ -f /vendor_dlkm/lib/modules/qca_cld3_fig_v2.ko ] && [ ! -f /data/local/nhsystem/qca_cld3_fig_v2.stock.ko ]; then
    cp -f /vendor_dlkm/lib/modules/qca_cld3_fig_v2.ko /data/local/nhsystem/qca_cld3_fig_v2.stock.ko
    chmod 644 /data/local/nhsystem/qca_cld3_fig_v2.stock.ko
fi

# 3. Install Android root binaries (/data/adb/ksu/bin)
for f in rm12-wifi rfctl mon-on mon-off rm12-mon-watchdog rm12-watchdog rm12-init; do
    [ -f "$PAYLOAD/$f" ] || continue
    rm -f "/data/adb/ksu/bin/$f"
    cp -f "$PAYLOAD/$f" "/data/adb/ksu/bin/$f"
    sed -i '1s|#!/bin/sh|#!/system/bin/sh|' "/data/adb/ksu/bin/$f"
    chmod 755 "/data/adb/ksu/bin/$f"
done
rm -f /data/adb/ksu/bin/rm12
ln -s rfctl /data/adb/ksu/bin/rm12

# 4. Sync into any detected chroot (Kali NetHunter, Stryker)
sync_chroot() {
    local root="$1"
    local moddir="$2"
    [ -d "$root/usr/local/bin" ] || return 0
    mkdir -p "$moddir" "$root/root/captures"
    if [ -f /data/local/nhsystem/rm12_mon_inject.ko ]; then
        rm -f "$moddir/rm12_mon_inject.ko"
        ln /data/local/nhsystem/rm12_mon_inject.ko "$moddir/rm12_mon_inject.ko" 2>/dev/null || \
            cp -f /data/local/nhsystem/rm12_mon_inject.ko "$moddir/rm12_mon_inject.ko"
    fi
    if [ -f /data/local/nhsystem/qca_cld3_fig_v2.stock.ko ]; then
        rm -f "$moddir/qca_cld3_fig_v2.ko" "$moddir/qca_cld3_fig_v2.stock.ko"
        ln /data/local/nhsystem/qca_cld3_fig_v2.stock.ko "$moddir/qca_cld3_fig_v2.ko" 2>/dev/null || \
            cp -f /data/local/nhsystem/qca_cld3_fig_v2.stock.ko "$moddir/qca_cld3_fig_v2.ko"
        ln /data/local/nhsystem/qca_cld3_fig_v2.stock.ko "$moddir/qca_cld3_fig_v2.stock.ko" 2>/dev/null || \
            cp -f /data/local/nhsystem/qca_cld3_fig_v2.stock.ko "$moddir/qca_cld3_fig_v2.stock.ko"
    fi
    for f in rm12-wifi rfctl mon-on mon-off iw airmon-ng hcxdumptool; do
        [ -f "$PAYLOAD/$f" ] || continue
        rm -f "$root/usr/local/bin/$f"
        cp -f "$PAYLOAD/$f" "$root/usr/local/bin/$f"
        sed -i '1s|#!/system/bin/sh|#!/bin/sh|' "$root/usr/local/bin/$f"
        chmod 755 "$root/usr/local/bin/$f"
    done
    rm -f "$root/usr/local/bin/rm12" "$root/usr/local/bin/rm12-watchdog" "$root/usr/local/bin/rm12-init"
    ln -s rfctl "$root/usr/local/bin/rm12"
    cat > "$root/usr/local/bin/rm12-watchdog" <<'WD_EOF'
#!/bin/sh
exec nsenter -t 1 -m -r -- /data/adb/ksu/bin/rm12-watchdog "$@"
WD_EOF
    cat > "$root/usr/local/bin/rm12-init" <<'INIT_EOF'
#!/bin/sh
exec nsenter -t 1 -m -r -- /data/adb/ksu/bin/rm12-init "$@"
INIT_EOF
    chmod 755 "$root/usr/local/bin/rm12-watchdog" "$root/usr/local/bin/rm12-init"
}

sync_chroot "$KALI" "$KALI/lib/modules"
sync_chroot "$STRYKER" "$STRYKER/lib/modules"
sync_chroot "$STRYKER" "$STRYKER/usr/lib/modules"

# --- rm12 safety guard: make NetHunter bootkali_init unable to rm -rf a
# populated sdcard mountpoint. Runs every boot via service.sh; idempotent.
# Defends against the same-filesystem bind trap that wiped internal storage,
# independent of the storage-heal fix, and re-applies after NetHunter updates.
for _bk in /data/data/com.offsec.nethunter/scripts/bootkali_init \
           /data/data/com.offsec.nethunter/assets/scripts/bootkali_init; do
    [ -f "$_bk" ] || continue
    grep -q 'rm12-guard' "$_bk" 2>/dev/null && continue
    grep -q 'rm -rf "$MNT/sdcard"' "$_bk" 2>/dev/null || continue
    cp -f "$_bk" "$_bk.rm12bak" 2>/dev/null || true
    sed -i 's#rm -rf "$MNT/sdcard"#if [ -e "$MNT/sdcard/Android" ] || [ -e "$MNT/sdcard/DCIM" ] || [ -e "$MNT/sdcard/Download" ] || [ -e "$MNT/sdcard/Documents" ]; then bklog "[rm12-guard] refusing rm -rf on populated sdcard"; else rm -rf "$MNT/sdcard"; fi#' "$_bk" 2>/dev/null || true
done
"""

CUSTOMIZE_SH = r"""#!/system/bin/sh
ui_print "================================================"
ui_print "  RedMagic 12 Pro Wi-Fi 7 Monitor+TX Suite"
ui_print "  rfctl v1.0 (RAM-only companion LKM)"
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
# Runs on boot/KSU service stage: ensures shims & .ko stay synced across chroots.
# Does NOT force monitor mode on boot so stock Android Wi-Fi stays normal.
MODDIR="${0%/*}"
sleep 5
MODDIR="$MODDIR" sh "$MODDIR/sync_payload.sh" >/dev/null 2>&1 || true
[ -x /data/adb/ksu/bin/rm12-mon-watchdog ] && setsid /data/adb/ksu/bin/rm12-mon-watchdog </dev/null >/dev/null 2>&1 &
"""

ACTION_SH = r"""#!/system/bin/sh
# KernelSU Manager Action (▶) button: run read-only device safety + radio status check
MODDIR="${0%/*}"
MODDIR="$MODDIR" sh "$MODDIR/sync_payload.sh" >/dev/null 2>&1 || true
[ -x /data/adb/ksu/bin/rm12-mon-watchdog ] && setsid /data/adb/ksu/bin/rm12-mon-watchdog </dev/null >/dev/null 2>&1 &
/data/adb/ksu/bin/rfctl safety
echo ""
/data/adb/ksu/bin/rfctl status
"""

UNINSTALL_SH = r"""#!/system/bin/sh
rmmod rm12_mon_inject >/dev/null 2>&1 || true
rm -f /data/adb/ksu/bin/rfctl /data/adb/ksu/bin/rm12 /data/adb/ksu/bin/rm12-wifi /data/adb/ksu/bin/mon-on /data/adb/ksu/bin/mon-off
rm -f /data/local/nhsystem/rm12_mon_inject.ko /dev/.rm12_syms.cache
for root in /data/local/nhsystem/kali-arm64 /data/local/stryker/release; do
    [ -d "$root/usr/local/bin" ] || continue
    rm -f "$root/usr/local/bin/rfctl" "$root/usr/local/bin/rm12" "$root/usr/local/bin/rm12-wifi" \
          "$root/usr/local/bin/mon-on" "$root/usr/local/bin/mon-off"
    rm -f "$root/lib/modules/rm12_mon_inject.ko" "$root/usr/lib/modules/rm12_mon_inject.ko"
done
"""

PAYLOAD_SCRIPTS = ["rfctl", "rm12-wifi", "mon-on", "mon-off", "iw", "airmon-ng", "hcxdumptool", "rm12-mon-watchdog", "rm12-watchdog", "rm12-init"]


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


def main():
    os.makedirs(RELEASES_DIR, exist_ok=True)
    if not os.path.isfile(PREBUILT_KO):
        raise SystemExit(f"Missing {PREBUILT_KO}")

    with zipfile.ZipFile(OUT_ZIP, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        add_text(zf, "module.prop", MODULE_PROP, 0o644)
        add_text(zf, "META-INF/com/google/android/update-binary", UPDATE_BINARY, 0o755)
        add_text(zf, "META-INF/com/google/android/updater-script", UPDATER_SCRIPT, 0o644)
        add_text(zf, "customize.sh", CUSTOMIZE_SH, 0o755)
        add_text(zf, "sync_payload.sh", SYNC_PAYLOAD_SH, 0o755)
        add_text(zf, "service.sh", SERVICE_SH, 0o755)
        add_text(zf, "action.sh", ACTION_SH, 0o755)
        add_text(zf, "uninstall.sh", UNINSTALL_SH, 0o755)
        add_file(zf, "payload/rm12_mon_inject.ko", PREBUILT_KO, 0o644)
        for fn in PAYLOAD_SCRIPTS:
            add_file(zf, f"payload/{fn}", os.path.join(SCRIPTS_DIR, fn), 0o755)

    print(f"[OK] Built {OUT_ZIP} ({os.path.getsize(OUT_ZIP):,} bytes)")
    with zipfile.ZipFile(OUT_ZIP, "r") as zf:
        for info in zf.infolist():
            print(f"  {info.filename:<45} {info.file_size:>8} bytes")


if __name__ == "__main__":
    main()
