#!/bin/sh
# Stryker custom-command helper. Because Stryker stores the commands in an
# EncryptedSharedPreferences store (AES, AndroidX Security), there is no safe
# script-writable target: the helper NEVER writes the prefs, it prints the two
# commands and drops a discoverable setup note.
set -u
REPO="$(cd "$(dirname "$0")/.." && pwd)"
BIN="$REPO/scripts/rm12-stryker-prefs"
fail=0
pass(){ echo "PASS: $1"; }
bad(){ echo "FAIL: $1"; fail=1; }

# fixture: an encrypted-style prefs file (opaque, no plaintext commands)
PREFS="$(mktemp)"
printf '<?xml version="1.0"?>\n<map>\n  <string name="AWif9yw1Igyt==">ZW5jcnlwdGVk</string>\n</map>\n' > "$PREFS"
SUM_BEFORE="$(cksum < "$PREFS")"
STROOT="$(mktemp -d)"; mkdir -p "$STROOT/root"

OUT="$(RM12_STRYKER_PREFS="$PREFS" RM12_STRYKER="$STROOT" sh "$BIN" 2>&1)"
rc=$?

[ "$rc" = 0 ] && pass "exit 0" || bad "exit $rc"
printf '%s' "$OUT" | grep -q 'mon-on' && pass "prints mon-on" || bad "does not print mon-on"
printf '%s' "$OUT" | grep -q 'mon-off' && pass "prints mon-off" || bad "does not print mon-off"
[ "$(cksum < "$PREFS")" = "$SUM_BEFORE" ] && pass "prefs file left byte-identical" || bad "prefs file was modified"
if [ -f "$STROOT/root/RM12-STRYKER-SETUP.txt" ] && grep -q 'mon-on' "$STROOT/root/RM12-STRYKER-SETUP.txt" && grep -q 'mon-off' "$STROOT/root/RM12-STRYKER-SETUP.txt"; then
    pass "setup note written with both commands"
else
    bad "setup note missing or incomplete"
fi

echo "---"
[ "$fail" = 0 ] && echo "ALL PASS" || echo "FAILURES"
exit $fail
