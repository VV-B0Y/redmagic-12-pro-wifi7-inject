#!/bin/sh
# Bring-up must be best-effort: no `set -e` in rm12-init, and sync must survive a
# missing optional payload file. Host-side (static + fake-root).
set -u
REPO="$(cd "$(dirname "$0")/.." && pwd)"
fail=0
pass(){ echo "PASS: $1"; }
bad(){ echo "FAIL: $1"; fail=1; }

INIT="$REPO/scripts/rm12-init"
if grep -Eq '^[[:space:]]*set -e([[:space:]]|$)' "$INIT"; then bad "rm12-init still has set -e"; else pass "rm12-init has no set -e"; fi
grep -q 'exec su -c' "$INIT" && pass "rm12-init keeps the root re-exec guard" || bad "rm12-init lost the root re-exec guard"

# sync survives missing optional files (regression guard)
SCRIPT="$REPO/scripts/rm12-sync-payload"
PAY="$(mktemp -d)"
for f in rfctl mon-on mon-off rm12-wifi; do printf '#!/bin/sh\n' > "$PAY/$f"; done
# deliberately omit iw / airmon-ng / hcxdumptool / .ko / watchdog
C="$(mktemp -d)"; mkdir -p "$C/stryker/usr/local/bin"
RM12_PAYLOAD="$PAY" RM12_KALI="$C/kali" RM12_STRYKER="$C/stryker" \
RM12_NHSYSTEM="$C/nh" RM12_HOST_BIN="$C/hb" sh "$SCRIPT" > "$C/log" 2>&1
rc=$?
[ "$rc" = 0 ] && pass "sync exit 0 despite missing optional files" || bad "sync aborted on missing optional files (exit $rc)"
[ -f "$C/stryker/usr/local/bin/rm12-wifi" ] && pass "sync installed the files that were present" || bad "sync skipped present files"

echo "---"
[ "$fail" = 0 ] && echo "ALL PASS" || echo "FAILURES"
exit $fail
