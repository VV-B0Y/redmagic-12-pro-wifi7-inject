#!/usr/bin/env bash
set -euo pipefail
export PATH=/usr/lib/llvm-21/bin:$PATH
KSRC="$HOME/rm12_inject/kernel"
KOUT="$HOME/rm12_inject/out"
M=/mnt/c/Users/GREN/redmagic-12-pro-wifi7-inject/kernel
echo "clang: $(clang --version | head -1)"
make -C "$KSRC" O="$KOUT" M="$M" \
    ARCH=arm64 LLVM=1 LLVM_IAS=1 CROSS_COMPILE=aarch64-linux-gnu- \
    modules -j"$(nproc)"
echo "=== result ==="
ls -lh "$M/rm12_cfr_probe.ko"
