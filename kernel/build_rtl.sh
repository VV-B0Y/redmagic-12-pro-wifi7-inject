#!/bin/bash
# Build RTL8812AU (88XXau, aircrack-ng) for RM12 GKI 6.18 against vendor 80211 CRCs.
set -u
export PATH=/usr/lib/llvm-21/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
RTL=/home/wboy/rtwo-build/src/rtl8812au
KOUT=/home/wboy/rm12_inject/out
PATCH=/mnt/c/Users/GREN/android-research/projects/rtwo-rf-ops/patches/rtl8812au_gki515_cfi.patch
cd "$RTL" || { echo "no rtl src"; exit 1; }

echo "== 0. apply CFI/GKI patch (idempotent) =="
if grep -q "RTW_FRANK_NOERROR" Makefile; then
    echo "  CFI patch already applied"
else
    patch -p1 --fuzz=3 --forward < "$PATCH" 2>&1 | tail -5
fi

echo "== 0b. GKI 6.18 timer-API compat shim (removed from_timer/del_timer_sync/del_timer) =="
cat > "$RTL/gki_compat.h" <<'HDR'
#ifndef _RM12_GKI_COMPAT_H
#define _RM12_GKI_COMPAT_H
#include <linux/version.h>
#include <linux/timer.h>
/* 6.15+: del_timer_sync/del_timer removed; 6.16+: from_timer removed */
#ifndef from_timer
#define from_timer(var, callback_timer, timer_fieldname) \
	timer_container_of(var, callback_timer, timer_fieldname)
#endif
#ifndef del_timer_sync
#define del_timer_sync(t) timer_delete_sync(t)
#endif
#ifndef del_timer
#define del_timer(t) timer_delete(t)
#endif
#endif /* _RM12_GKI_COMPAT_H */
HDR
# force-include it into every TU so the macros are defined before any driver code
if ! grep -q "gki_compat.h" Makefile; then
    printf '\nEXTRA_CFLAGS += -include $(src)/gki_compat.h\n' >> Makefile
    echo "  Makefile: added -include gki_compat.h"
else
    echo "  Makefile: compat include already present"
fi

echo "== 1. platform: I386_PC=n, ARM64=y =="
sed -i 's/^CONFIG_PLATFORM_I386_PC = y/CONFIG_PLATFORM_I386_PC = n/' Makefile
sed -i 's/^CONFIG_PLATFORM_ARM64_RPI = n/CONFIG_PLATFORM_ARM64_RPI = y/' Makefile
grep -nE "^CONFIG_PLATFORM_I386_PC|^CONFIG_PLATFORM_ARM64_RPI" Makefile

echo "== 2. build (from inside src dir; KSRC override; warn-only modpost) =="
LOG=/tmp/rtl_build.log
make KSRC="$KOUT" KVER=6.18.21-android17-5 \
     ARCH=arm64 LLVM=1 LLVM_IAS=1 CROSS_COMPILE=aarch64-linux-gnu- \
     KBUILD_MODPOST_WARN=1 -j"$(nproc)" modules > "$LOG" 2>&1
echo "  exit=$?  loglines=$(wc -l < $LOG)"
echo "  ---- first errors ----"; grep -nE ": error:|Error [0-9]|undefined|implicit declaration" "$LOG" | head -20
echo "  ---- tail ----"; tail -6 "$LOG"
echo "== 3. produced .ko =="
find "$RTL" -maxdepth 1 -name '*.ko' -printf '%p  %s bytes\n'
