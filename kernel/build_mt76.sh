#!/usr/bin/env bash
# Build the mt76x2u (MediaTek MT7612U) module stack out-of-tree against GKI 6.18,
# linking to the device's loaded vendor cfg80211/mac80211 ABI (merged Module.symvers).
set -euo pipefail
export PATH=/usr/lib/llvm-21/bin:$PATH
KSRC="$HOME/rm12_inject/kernel"
KOUT="$HOME/rm12_inject/out"
MREL=drivers/net/wireless/mediatek/mt76

echo "clang: $(clang --version | head -1)"
echo "== modules_prepare (regenerate auto.conf from .config) =="
make -C "$KSRC" O="$KOUT" ARCH=arm64 LLVM=1 LLVM_IAS=1 CROSS_COMPILE=aarch64-linux-gnu- modules_prepare 2>&1 | tail -4
echo "  auto.conf MT76x2U: $(grep -E 'CONFIG_MT76x2U|CONFIG_NL80211_TESTMODE' "$KOUT/include/config/auto.conf" 2>/dev/null | tr '\n' ' ')"
echo "== build =="
make -C "$KSRC" O="$KOUT" M="$MREL" \
    ARCH=arm64 LLVM=1 LLVM_IAS=1 CROSS_COMPILE=aarch64-linux-gnu- \
    modules -j"$(nproc)" 2>&1 | tail -25

echo "== produced .ko =="
find "$KOUT/$MREL" -name '*.ko' -printf '%f  %s bytes\n' 2>/dev/null | sort
