#!/usr/bin/env bash
set -euo pipefail

# Build rm12_mon_inject.ko against a prepared GKI 6.18.21 kernel output tree.
# Override KSRC / KOUT / CLANG_BIN / MOD_DIR via environment variables if needed.
KSRC="${KSRC:-$HOME/rm12_inject/kernel}"
KOUT="${KOUT:-$HOME/rm12_inject/out}"
CLANG_BIN="${CLANG_BIN:-$HOME/rm12_inject/clang/bin}"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

export PATH="$CLANG_BIN:$PATH"
make -C "$KSRC" O="$KOUT" M="$SCRIPT_DIR" \
    ARCH=arm64 LLVM=1 LLVM_IAS=1 CC=clang LD=ld.lld \
    CROSS_COMPILE=aarch64-linux-gnu- modules -j"$(nproc)"

ls -lh "$SCRIPT_DIR/rm12_mon_inject.ko"
