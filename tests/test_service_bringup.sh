#!/bin/sh
# Verifies the module's service.sh (emitted by build_ksu_module.py --emit) runs the
# modern bring-up (rm12-init) and no longer launches the retired rm12-mon-watchdog.
set -u
REPO="$(cd "$(dirname "$0")/.." && pwd)"
fail=0
pass(){ echo "PASS: $1"; }
bad(){ echo "FAIL: $1"; fail=1; }

SVC="$(cd "$REPO" && python build_ksu_module.py --emit service.sh 2>/dev/null)"

# --emit must print ONLY the service.sh text (a shell script), not build output.
case "$SVC" in
  "#!/system/bin/sh"*) pass "--emit service.sh emits a script" ;;
  *) bad "--emit service.sh did not emit a script"; SVC="" ;;
esac

echo "$SVC" | grep -q 'rm12-init' && pass "service.sh calls rm12-init" || bad "service.sh does not call rm12-init"
if echo "$SVC" | grep -q 'rm12-mon-watchdog'; then bad "service.sh still launches rm12-mon-watchdog"; else pass "service.sh no longer launches rm12-mon-watchdog"; fi

# The KSU Manager Action (play) button must ALSO not resurrect the retired global watchdog.
ACT="$(cd "$REPO" && python build_ksu_module.py --emit action.sh 2>/dev/null)"
case "$ACT" in
  "#!/system/bin/sh"*) pass "--emit action.sh emits a script" ;;
  *) bad "--emit action.sh did not emit a script"; ACT="" ;;
esac
if echo "$ACT" | grep -q 'rm12-mon-watchdog'; then bad "action.sh still launches rm12-mon-watchdog"; else pass "action.sh no longer launches rm12-mon-watchdog"; fi

echo "---"
[ "$fail" = 0 ] && echo "ALL PASS" || echo "FAILURES"
exit $fail
