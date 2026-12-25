#!/bin/sh
# Host-side guard tests for scripts/rm12-sync-payload using fake-root trees.
# No device needed: all paths are redirected via RM12_* env overrides.
set -u
REPO="$(cd "$(dirname "$0")/.." && pwd)"
SCRIPT="$REPO/scripts/rm12-sync-payload"
fail=0
pass(){ echo "PASS: $1"; }
bad(){ echo "FAIL: $1"; fail=1; }

PAY="$(mktemp -d)"
for f in rm12-wifi rfctl mon-on mon-off iw airmon-ng hcxdumptool airodump-ng aireplay-ng wifite \
         rm12-mon-watchdog rm12-watchdog rm12-init rm12-stryker-restore-watch; do
    printf '#!/bin/sh\necho stub %s\n' "$f" > "$PAY/$f"
done
printf '#!/usr/bin/env python3\nprint("stub")\n' > "$PAY/wifite-handshake-patch.py"
printf 'FAKEKO' > "$PAY/rm12_mon_inject.ko"
mkdir -p "$PAY/ext80211/mt76" "$PAY/ext80211/ath9k" "$PAY/ext80211/rtl" "$PAY/firmware"
printf 'FAKEMT76' > "$PAY/ext80211/mt76/mt76x2u.ko"
printf 'FAKEATH9K' > "$PAY/ext80211/ath9k/ath9k_htc.ko"
printf 'FAKERTL' > "$PAY/ext80211/rtl/88XXau.ko"
printf 'FAKEFW' > "$PAY/firmware/mt7662.bin"

run_sync() { # $1 = case root ; echoes exit code
    root="$1"
    RM12_PAYLOAD="$PAY" RM12_KALI="$root/kali" RM12_STRYKER="$root/stryker" \
    RM12_NHSYSTEM="$root/nhsystem" RM12_HOST_BIN="$root/hostbin" RM12_FIRMWARE="$root/firmware" \
    sh "$SCRIPT" > "$root/out.log" 2>&1
    echo $?
}

# --- test_nethunter_only ---
C="$(mktemp -d)"; mkdir -p "$C/kali/usr/local/bin"
rc=$(run_sync "$C")
[ "$rc" = 0 ] && pass "nethunter_only: exit 0" || bad "nethunter_only: exit $rc"
[ -f "$C/kali/usr/local/bin/rm12-wifi" ] && pass "nethunter_only: kali got rm12-wifi" || bad "nethunter_only: kali missing rm12-wifi"
[ ! -e "$C/stryker/usr/local/bin/rm12-wifi" ] && pass "nethunter_only: no stryker artifacts" || bad "nethunter_only: stryker artifacts leaked"

# --- test_stryker_only ---
C="$(mktemp -d)"; mkdir -p "$C/stryker/usr/local/bin"
rc=$(run_sync "$C")
[ "$rc" = 0 ] && pass "stryker_only: exit 0" || bad "stryker_only: exit $rc"
[ -f "$C/stryker/usr/local/bin/rm12-wifi" ] && pass "stryker_only: stryker got rm12-wifi" || bad "stryker_only: stryker missing rm12-wifi"
[ ! -e "$C/kali/usr/local/bin/rm12-wifi" ] && pass "stryker_only: no kali artifacts" || bad "stryker_only: kali artifacts leaked"
head -1 "$C/hostbin/rm12-wifi" 2>/dev/null | grep -q '#!/system/bin/sh' && pass "stryker_only: host shebang rewritten" || bad "stryker_only: host shebang not rewritten"

# --- test_watchdog_stryker_only ---
C="$(mktemp -d)"; mkdir -p "$C/stryker/usr/local/bin" "$C/kali/usr/local/bin"
rc=$(run_sync "$C")
[ "$rc" = 0 ] && pass "watchdog: exit 0" || bad "watchdog: exit $rc"
if [ -f "$C/stryker/usr/local/bin/rm12-stryker-restore-watch" ]; then pass "watchdog: in stryker chroot"; else bad "watchdog: missing from stryker chroot"; fi
head -1 "$C/stryker/usr/local/bin/rm12-stryker-restore-watch" 2>/dev/null | grep -q '#!/bin/sh' && pass "watchdog: chroot shebang /bin/sh" || bad "watchdog: wrong shebang in chroot"
[ ! -e "$C/kali/usr/local/bin/rm12-stryker-restore-watch" ] && pass "watchdog: absent from kali chroot" || bad "watchdog: leaked into kali chroot"
[ ! -e "$C/hostbin/rm12-stryker-restore-watch" ] && pass "watchdog: absent from host bin" || bad "watchdog: leaked into host bin"

# --- test_half_bootstrapped ---
C="$(mktemp -d)"; mkdir -p "$C/stryker"   # dir exists, no usr/local/bin
rc=$(run_sync "$C")
[ "$rc" = 0 ] && pass "half: exit 0" || bad "half: exit $rc"
[ ! -e "$C/stryker/usr/local/bin/rm12-wifi" ] && pass "half: skipped cleanly" || bad "half: wrote into half-bootstrapped chroot"

# --- test_idempotent ---
C="$(mktemp -d)"; mkdir -p "$C/stryker/usr/local/bin"
run_sync "$C" >/dev/null
rc=$(run_sync "$C")
[ "$rc" = 0 ] && pass "idempotent: 2nd run exit 0" || bad "idempotent: 2nd run exit $rc"
[ -e "$C/stryker/usr/local/bin/rm12" ] && pass "idempotent: rm12 alias present" || bad "idempotent: rm12 alias missing"

# --- test_orphan_prune ---
# A retired/renamed shim recorded in a prior run's manifest must be removed on the next
# sync; an unrelated tool the user put in the same dir (never in our manifest) must survive.
C="$(mktemp -d)"; mkdir -p "$C/kali/usr/local/bin"
run_sync "$C" >/dev/null                                 # 1st run: writes .rm12-manifest
for d in "$C/hostbin" "$C/kali/usr/local/bin"; do
    printf '#!/bin/sh\n' > "$d/rm12-auto"                # retired managed shim (orphan)
    echo rm12-auto >> "$d/.rm12-manifest"               # prior run recorded it as managed
    printf '#!/bin/sh\n' > "$d/mytool"                  # user's own tool, NOT managed
done
rc=$(run_sync "$C")                                      # 2nd run: should prune the orphan
[ "$rc" = 0 ] && pass "orphan: exit 0" || bad "orphan: exit $rc"
[ ! -e "$C/hostbin/rm12-auto" ] && pass "orphan: retired host shim pruned" || bad "orphan: host shim lingered"
[ ! -e "$C/kali/usr/local/bin/rm12-auto" ] && pass "orphan: retired chroot shim pruned" || bad "orphan: chroot shim lingered"
[ -e "$C/hostbin/mytool" ] && pass "orphan: unrelated host tool preserved" || bad "orphan: deleted unrelated host tool"
[ -e "$C/kali/usr/local/bin/mytool" ] && pass "orphan: unrelated chroot tool preserved" || bad "orphan: deleted unrelated chroot tool"
[ -e "$C/hostbin/rm12-wifi" ] && pass "orphan: managed shim still present" || bad "orphan: managed shim removed"

# --- test_ext80211_staging ---
# Prebuilt external-adapter modules + firmware in the payload must land at the paths
# rm12-usbwifi/rm12-init expect, with no on-device build step required.
C="$(mktemp -d)"; mkdir -p "$C/kali/usr/local/bin"
rc=$(run_sync "$C")
[ "$rc" = 0 ] && pass "ext80211: exit 0" || bad "ext80211: exit $rc"
[ -f "$C/nhsystem/ext80211/mt76/mt76x2u.ko" ] && pass "ext80211: mt76 staged" || bad "ext80211: mt76 missing"
[ -f "$C/nhsystem/ext80211/ath9k/ath9k_htc.ko" ] && pass "ext80211: ath9k staged" || bad "ext80211: ath9k missing"
[ -f "$C/nhsystem/ext80211/rtl/88XXau.ko" ] && pass "ext80211: rtl staged" || bad "ext80211: rtl missing"
[ -f "$C/firmware/mt7662.bin" ] && pass "ext80211: firmware staged" || bad "ext80211: firmware missing"

# --- test_wifite_handshake_patch_guarded ---
# Even without a working `chroot` binary (true of this host test env) and with a
# fake /opt/wifite-2.8.1 present in the chroot tree, sync must still exit 0 -- the
# patch invocation is best-effort (`|| true`), never a hard dependency of the sync.
C="$(mktemp -d)"; mkdir -p "$C/kali/usr/local/bin" "$C/kali/opt/wifite-2.8.1/wifite/model" "$C/kali/tmp"
printf '    def aircrack_handshakes(self):\n        pass\n        else:\n            return []\n' \
    > "$C/kali/opt/wifite-2.8.1/wifite/model/handshake.py"
rc=$(run_sync "$C")
[ "$rc" = 0 ] && pass "wifite_patch: exit 0 even without a chroot binary" || bad "wifite_patch: exit $rc"

echo "---"
[ "$fail" = 0 ] && echo "ALL PASS" || echo "FAILURES"
exit $fail
