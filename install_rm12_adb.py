#!/usr/bin/env python3
"""
1-command ADB installer (FALLBACK path) for the RedMagic 12 Pro Wi-Fi 7 harness.

The on-device KernelSU module (build_ksu_module.py) is the PRIMARY install path. This
thin wrapper exists only for a PC-driven install: it pushes the same payload and runs
the canonical scripts/rm12-sync-payload, so there is no second copy of the lay-down
logic and the two paths cannot drift. Installs strictly under /data (no locked-partition
writes) across Android root, the Kali NetHunter chroot, and the Stryker chroot (each
skipped if absent).
"""
import argparse
import os
import shutil
import subprocess
import sys

from build_ksu_module import PAYLOAD_SCRIPTS  # single source of truth for the file list

HERE = os.path.dirname(os.path.abspath(__file__))
KO_LOCAL = os.path.join(HERE, "prebuilt", "rm12_mon_inject.ko")
SCRIPTS_DIR = os.path.join(HERE, "scripts")
SYNC_LOCAL = os.path.join(SCRIPTS_DIR, "rm12-sync-payload")
STAGE = "/data/local/tmp/rm12_install"

# On-device: strip CR from every staged script (pushed files may carry CRLF), then run
# the canonical sync with RM12_PAYLOAD pointed at the staged dir. No `set -e`.
RUN_SH = (
    "cd {stage} || exit 1; "
    "for f in *; do [ \"$f\" = rm12_mon_inject.ko ] && continue; "
    "tr -d '\\r' < \"$f\" > \"$f.lf\" && mv \"$f.lf\" \"$f\"; done; "
    "chmod 755 rm12-sync-payload; "
    "RM12_PAYLOAD={stage} sh {stage}/rm12-sync-payload; "
    "echo '[OK] rfctl Wi-Fi 7 harness synced across Android + any chroot. Run rfctl (safety|status).'"
).format(stage=STAGE)

# RUN_SH is multi-statement. `adb shell` re-joins argv and the DEVICE shell parses ; and
# || BEFORE su runs, so passing it as `su -c <RUN_SH>` would run everything after the
# first `;` UNPRIVILEGED. Pipe it to `sh -s` via stdin instead so the whole script runs
# as root. su re-joins its own post-`-c` args, so "sh -s" survives as one command.
RUN_ARGV = ["su", "-c", "sh -s"]


def main():
    ap = argparse.ArgumentParser(
        description="Install the RM12 Wi-Fi 7 harness via ADB (fallback; the KSU module is primary)")
    ap.add_argument("--adb", default=shutil.which("adb") or "adb", help="Path to adb executable")
    ap.add_argument("--serial", default=None, help="ADB device serial (optional if only one device)")
    args = ap.parse_args()

    adb = [args.adb] + (["-s", args.serial] if args.serial else [])

    if not os.path.isfile(KO_LOCAL):
        sys.exit(f"ERROR: Missing prebuilt module: {KO_LOCAL}")

    subprocess.run(adb + ["shell", f"mkdir -p {STAGE}"], check=True)
    subprocess.run(adb + ["push", KO_LOCAL, f"{STAGE}/rm12_mon_inject.ko"], check=True)
    subprocess.run(adb + ["push", SYNC_LOCAL, f"{STAGE}/rm12-sync-payload"], check=True)
    for fn in PAYLOAD_SCRIPTS:
        subprocess.run(adb + ["push", os.path.join(SCRIPTS_DIR, fn), f"{STAGE}/{fn}"], check=True)

    p = subprocess.run(adb + ["shell"] + RUN_ARGV, input=RUN_SH, text=True)
    sys.exit(p.returncode)


if __name__ == "__main__":
    main()
