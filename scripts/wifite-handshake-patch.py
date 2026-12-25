#!/usr/bin/env python3
"""
Fixes a real upstream wifite bug: Handshake.aircrack_handshakes() in
wifite/model/handshake.py checks for the substring "potential target" in
`aircrack-ng -b <bssid> <capfile>` output to decide whether a capture holds
a real handshake. On the aircrack-ng version in this environment, `-b`
suppresses the per-BSSID "(N handshake)" count entirely -- aircrack-ng
prints "N potential targets" for ANY matching BSSID whether or not it has
a handshake. Result: wifite marks every capture of a known BSSID as a
"valid handshake" even when it holds zero EAPOL frames.

Verified against this environment's aircrack-ng (2026-12-25): running
`aircrack-ng -b <bssid> <cap>` prints "1 potential targets" for both a
genuine (1 handshake) capture AND a (0 handshake) capture. Running
`aircrack-ng <cap>` (no -b) correctly prints "WPA (N handshake)" in its
listing table.

Fix: drop -b, parse the listing table for our BSSID's own "(N handshake)"
count, and only report success when N > 0.

Idempotent: safe to run against an already-patched file (no-op) or one
whose wifite version doesn't match the known-buggy source (no-op, logged).
"""
import re
import sys

TARGET = sys.argv[1] if len(sys.argv) > 1 else "/opt/wifite-2.8.1/wifite/model/handshake.py"
MARKER = "NOTE(rm12)"

OLD_METHOD_RE = re.compile(
    r"    def aircrack_handshakes\(self\):\n"
    r"(?:.*?\n)*?"
    r"        else:\n"
    r"            return \[\]\n",
    re.MULTILINE,
)

NEW_METHOD = '''    def aircrack_handshakes(self):
        """Returns tuple (BSSID,None) if aircrack-ng confirms a handshake count >= 1 for self.bssid in self.capfile"""
        # NOTE(rm12): invoking with -b suppresses aircrack-ng's per-BSSID
        # handshake count on this aircrack-ng version; it only prints
        # "N potential targets" (true for ANY matching BSSID, handshake or
        # not). Run without -b so the listing table's "(N handshake)" is
        # actually shown, then parse the count for our specific BSSID.
        if not self.bssid:
            return []  # Aircrack requires BSSID

        command = [
            'aircrack-ng',
            self.capfile
        ]

        proc = Process(command, devnull=False)
        output = proc.stdout()

        bssid_escaped = re.escape(self.bssid)
        match = re.search(
            r'%s\\s+\\S.*?\\(\\s*(\\d+)\\s+handshake' % bssid_escaped,
            output,
            re.IGNORECASE
        )
        if match and int(match.group(1)) > 0:
            return [(self.bssid, None)]
        else:
            return []
'''


def main():
    try:
        with open(TARGET, "r") as f:
            src = f.read()
    except OSError as e:
        print(f"NOT_FOUND: {e}")
        return 0

    if MARKER in src:
        print("ALREADY_PATCHED")
        return 0

    if not OLD_METHOD_RE.search(src):
        print("PATTERN_NOT_FOUND (wifite version mismatch; left untouched)")
        return 0

    new_src = OLD_METHOD_RE.sub(lambda m: NEW_METHOD, src, count=1)
    with open(TARGET, "w") as f:
        f.write(new_src)
    print("PATCHED_OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
