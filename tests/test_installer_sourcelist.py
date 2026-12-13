#!/usr/bin/env python3
"""install_rm12_adb.py must be a thin wrapper over scripts/rm12-sync-payload:
no second copy of the lay-down logic, and its file list is the SAME object as
build_ksu_module.PAYLOAD_SCRIPTS so the two can't drift."""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)

fail = 0
def check(ok, label):
    global fail
    print(("PASS: " if ok else "FAIL: ") + label)
    if not ok:
        fail = 1

import build_ksu_module
import install_rm12_adb

src = open(os.path.join(ROOT, "install_rm12_adb.py"), encoding="utf-8").read()

check(not hasattr(install_rm12_adb, "INSTALL_SH"), "no embedded INSTALL_SH lay-down copy")
check("INSTALL_SH" not in src, "INSTALL_SH constant removed from source")
check("rm12-sync-payload" in src, "installer references rm12-sync-payload")
check(getattr(install_rm12_adb, "PAYLOAD_SCRIPTS", None) is build_ksu_module.PAYLOAD_SCRIPTS,
      "installer imports PAYLOAD_SCRIPTS from build_ksu_module (single source)")

# adb shell re-joins argv and the DEVICE shell parses ; and || BEFORE su runs, so a
# multi-statement script passed as `su -c <script>` runs mostly unprivileged (installs
# nothing, still exits 0). The script must be piped to `sh -s` via stdin instead.
run_argv = getattr(install_rm12_adb, "RUN_ARGV", None)
check(run_argv == ["su", "-c", "sh -s"],
      "root script runs via `su -c sh -s` reading from stdin, not a multi-statement -c arg")
check(all(";" not in a and "||" not in a for a in (run_argv or [";"])),
      "no multi-statement script passed as an adb-shell/su argument (adb re-splits it on-device)")

print("---")
print("ALL PASS" if fail == 0 else "FAILURES")
sys.exit(fail)
