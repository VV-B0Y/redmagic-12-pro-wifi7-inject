#!/usr/bin/env bash
# Build ath9k_htc (AR9271) for RM12 GKI 6.18 against vendor 80211 CRCs.
set -uo pipefail
export PATH=/usr/lib/llvm-21/bin:$PATH
KSRC="$HOME/rm12_inject/kernel"
KOUT="$HOME/rm12_inject/out"
MREL=drivers/net/wireless/ath
A="$KSRC/$MREL/ath9k"
cd "$KSRC"

echo "== 0. drop 'select MAC80211_LEDS' from ath9k Kconfig (idempotent) =="
# vendor mac80211 was built WITHOUT LED triggers; ath9k Kconfig force-selects
# MAC80211_LEDS when LEDS_CLASS=y, which scripts/config -d cannot override.
# Remove the select so the symbol stays off and ath9k's LED paths compile out.
if grep -q "^[[:space:]]*select MAC80211_LEDS" "$A/Kconfig"; then
    sed -i 's|^\([[:space:]]*\)select MAC80211_LEDS.*|\1# select MAC80211_LEDS removed (GKI vendor mac80211 lacks LED syms)|' "$A/Kconfig"
    echo "  ath9k/Kconfig: removed $(grep -c 'MAC80211_LEDS removed' "$A/Kconfig") select line(s)"
else
    echo "  ath9k/Kconfig: already patched"
fi

echo "== 1. enable config (WLAN_VENDOR_ATH=y, ATH9K_HTC=m; MAC80211_LEDS off) =="
./scripts/config --file "$KOUT/.config" -e WLAN_VENDOR_ATH -m ATH9K_HTC -m ATH9K_HW -m ATH9K_COMMON -d MAC80211_LEDS
make -C "$KSRC" O="$KOUT" ARCH=arm64 LLVM=1 LLVM_IAS=1 CROSS_COMPILE=aarch64-linux-gnu- olddefconfig 2>&1 | tail -2
# olddefconfig may re-default MAC80211_LEDS=y; force it off and confirm
./scripts/config --file "$KOUT/.config" -d MAC80211_LEDS
echo "  -> $(grep -iE 'CONFIG_ATH9K_HTC=|CONFIG_ATH9K_HW=|CONFIG_ATH9K_COMMON=|CONFIG_ATH=|CONFIG_MAC80211_LEDS' "$KOUT/.config" | tr '\n' ' ')"

echo "== 2. apply GKI 6.18 source workarounds (idempotent) =="
# usb_get_urb is not exported on GKI -> use inline kref_get
if grep -q "usb_get_urb(tx_buf->urb);" "$A/hif_usb.c"; then
    sed -i 's/usb_get_urb(tx_buf->urb);/kref_get(\&tx_buf->urb->kref); \/* GKI: usb_get_urb unexported *\//' "$A/hif_usb.c"
    echo "  hif_usb.c: patched usb_get_urb -> kref_get ($(grep -c 'kref_get(&tx_buf->urb->kref)' "$A/hif_usb.c") sites)"
else
    echo "  hif_usb.c: already patched ($(grep -c 'kref_get(&tx_buf->urb->kref)' "$A/hif_usb.c") sites)"
fi
# usb_interrupt_msg has a text symbol but is NOT in __ksymtab (unexported on GKI);
# usb_bulk_msg is exported and identical signature -> standard ath9k_htc GKI swap.
if grep -q "usb_interrupt_msg(udev" "$A/hif_usb.c"; then
    sed -i 's/usb_interrupt_msg(udev,/usb_bulk_msg(udev, \/* GKI: usb_interrupt_msg unexported *\//' "$A/hif_usb.c"
    echo "  hif_usb.c: patched usb_interrupt_msg -> usb_bulk_msg"
else
    echo "  hif_usb.c: usb_interrupt_msg already swapped"
fi
# wiphy_rfkill_stop_polling not exported on GKI -> drop (driver tolerates)
if grep -qE "^\s*wiphy_rfkill_stop_polling\(hw->wiphy\);" "$A/htc_drv_init.c"; then
    sed -i 's|^\(\s*\)wiphy_rfkill_stop_polling(hw->wiphy);|\1/* wiphy_rfkill_stop_polling(hw->wiphy); GKI: unexported */|' "$A/htc_drv_init.c"
    echo "  htc_drv_init.c: commented wiphy_rfkill_stop_polling"
else
    echo "  htc_drv_init.c: already patched"
fi

echo "== 3. syncconfig (regen auto.conf, no vdso) =="
make -C "$KSRC" O="$KOUT" ARCH=arm64 LLVM=1 LLVM_IAS=1 CROSS_COMPILE=aarch64-linux-gnu- syncconfig 2>&1 | tail -3
echo "  auto.conf ATH9K: $(grep -E 'CONFIG_ATH9K_HTC|CONFIG_ATH9K_HW' "$KOUT/include/config/auto.conf" 2>/dev/null | tr '\n' ' ')"

echo "== 4. build ath (M=, modpost warn-only) =="
make -C "$KSRC" O="$KOUT" M="$MREL" KBUILD_MODPOST_WARN=1 \
    ARCH=arm64 LLVM=1 LLVM_IAS=1 CROSS_COMPILE=aarch64-linux-gnu- \
    modules -j"$(nproc)" 2>&1 | grep -viE '^\s*(CC|LD|AR|GEN|UPD|CHK|MODPOST|MKELF)\b' | grep -iE 'error|warning: .*undefined|\.ko' | tail -30

echo "== 5. produced .ko (check both KOUT and KSRC trees) =="
for T in "$KOUT/$MREL" "$KSRC/$MREL"; do
    find "$T" -name '*.ko' -printf '%p  %s bytes\n' 2>/dev/null
done | sort -u
