#!/usr/bin/env python3
"""
1-command ADB installer for RedMagic 12 Pro internal Wi-Fi 7 monitor + TX harness.
Installs strictly under /data (no locked partition modifications) across:
  - Android root (/data/adb/ksu/bin, /data/local/nhsystem)
  - Kali NetHunter chroot (/data/local/nhsystem/kali-arm64), if present
  - Stryker chroot (/data/local/stryker/release), if present
"""
import argparse
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
KO_LOCAL = os.path.join(HERE, "prebuilt", "rm12_mon_inject.ko")
SCRIPTS_DIR = os.path.join(HERE, "scripts")

INSTALL_SH = r"""#!/system/bin/sh
set -e
KALI="/data/local/nhsystem/kali-arm64"
STRYKER="/data/local/stryker/release"
STAGE="/data/local/tmp/rm12_install"

mkdir -p /data/local/nhsystem /data/adb/ksu/bin

# 1. Install companion kernel module
cp "$STAGE/rm12_mon_inject.ko" /data/local/nhsystem/rm12_mon_inject.ko
chmod 644 /data/local/nhsystem/rm12_mon_inject.ko

# Cache stock qca_cld3_fig_v2.ko for chroot-safe `rm12-wifi reset`
if [ -f /vendor_dlkm/lib/modules/qca_cld3_fig_v2.ko ] && [ ! -f /data/local/nhsystem/qca_cld3_fig_v2.stock.ko ]; then
    cp /vendor_dlkm/lib/modules/qca_cld3_fig_v2.ko /data/local/nhsystem/qca_cld3_fig_v2.stock.ko
    chmod 644 /data/local/nhsystem/qca_cld3_fig_v2.stock.ko
fi

# 2. Install Android root binaries (rfctl primary + rm12 symlink alias)
for f in rm12-wifi rfctl mon-on mon-off; do
    rm -f "/data/adb/ksu/bin/$f"
    cp "$STAGE/$f" "/data/adb/ksu/bin/$f"
    sed -i '1s|#!/bin/sh|#!/system/bin/sh|' "/data/adb/ksu/bin/$f"
    chmod 755 "/data/adb/ksu/bin/$f"
done
rm -f /data/adb/ksu/bin/rm12
ln -s rfctl /data/adb/ksu/bin/rm12

install_chroot() {
    local root="$1"
    local moddir="$2"
    [ -d "$root/usr/local/bin" ] || return 0
    echo "[*] Installing into chroot: $root"
    mkdir -p "$moddir" "$root/root/captures"
    rm -f "$moddir/rm12_mon_inject.ko"
    ln /data/local/nhsystem/rm12_mon_inject.ko "$moddir/rm12_mon_inject.ko"
    if [ -f /data/local/nhsystem/qca_cld3_fig_v2.stock.ko ]; then
        rm -f "$moddir/qca_cld3_fig_v2.ko"
        ln /data/local/nhsystem/qca_cld3_fig_v2.stock.ko "$moddir/qca_cld3_fig_v2.ko"
    fi
    for f in rm12-wifi rfctl mon-on mon-off iw airmon-ng hcxdumptool; do
        rm -f "$root/usr/local/bin/$f"
        cp "$STAGE/$f" "$root/usr/local/bin/$f"
        sed -i '1s|#!/system/bin/sh|#!/bin/sh|' "$root/usr/local/bin/$f"
        chmod 755 "$root/usr/local/bin/$f"
    done
    rm -f "$root/usr/local/bin/rm12"
    ln -s rfctl "$root/usr/local/bin/rm12"
}

install_chroot "$KALI" "$KALI/lib/modules"
install_chroot "$STRYKER" "$STRYKER/usr/lib/modules"

rm -rf "$STAGE"
echo "[OK] rfctl Wi-Fi 7 harness installed. Run 'rfctl' (or 'rfctl safety' / 'rfctl status')."
"""


def main():
    ap = argparse.ArgumentParser(description="Install RM12 Wi-Fi 7 monitor+TX harness via ADB")
    ap.add_argument("--adb", default=shutil.which("adb") or "adb", help="Path to adb executable")
    ap.add_argument("--serial", default=None, help="ADB device serial (optional if only one device connected)")
    args = ap.parse_args()

    adb_base = [args.adb] + (["-s", args.serial] if args.serial else [])

    if not os.path.isfile(KO_LOCAL):
        sys.exit(f"ERROR: Missing prebuilt module: {KO_LOCAL}")

    subprocess.run(adb_base + ["shell", "mkdir -p /data/local/tmp/rm12_install"], check=True)
    subprocess.run(adb_base + ["push", KO_LOCAL, "/data/local/tmp/rm12_install/rm12_mon_inject.ko"], check=True)
    for fn in ["rm12-wifi", "rfctl", "mon-on", "mon-off", "iw", "airmon-ng", "hcxdumptool"]:
        subprocess.run(adb_base + ["push", os.path.join(SCRIPTS_DIR, fn), f"/data/local/tmp/rm12_install/{fn}"], check=True)

    p = subprocess.run(adb_base + ["shell", "su", "-c", "sh -s"], input=INSTALL_SH, text=True)
    sys.exit(p.returncode)


if __name__ == "__main__":
    main()
