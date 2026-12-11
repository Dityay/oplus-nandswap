#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
SRC="$DIR/src/init_oplus_nandswap.c"
OUT="$DIR/out/init.oplus.nandswap.bin"
#STAGE="$DIR/vendor/bin/init.oplus.nandswap.bin"

NDK="${ANDROID_NDK_HOME:-/home/butterscotch/android-ndk-r27d}"
CC="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android31-clang"
READELF="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf"

[ -f "$SRC" ] || { echo "source not found: $SRC" >&2; exit 1; }

mkdir -p "$(dirname "$OUT")" #"$(dirname "$STAGE")"

"$CC" -O2 -s -Wall -Wextra \
    -o "$OUT" \
    "$SRC"

#install -m 0755 "$OUT" "$STAGE"

ls -la "$OUT" #"$STAGE"
"$READELF" -d "$OUT" | grep NEEDED
