#!/bin/sh
# Build leegao/bcn_layer (MIT, pinned) as libVkLayer_bcn.so. Usage: build_bcn_layer.sh NDK OUTDIR CMAKE NINJA
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
NDK=$1; OUT=$2; CMAKE=$3; NINJA=$4
SRC=$ROOT/third_party/bcn_layer
REV=68b7292
if [ ! -d "$SRC" ]; then
  git clone -q https://github.com/leegao/bcn_layer "$SRC"
  git -C "$SRC" checkout -q $REV
  git -C "$SRC" submodule update -q --init --recursive
fi
cp "$ROOT/android/native/bcn_layer_exports.cpp" "$SRC/src/"
for p in "$ROOT"/patches/bcn_layer/*.patch; do
  # skip if already applied; otherwise fail the build rather than ship unpatched
  git -C "$SRC" apply --reverse --check "$p" 2>/dev/null || git -C "$SRC" apply "$p"
done
SLANG=$ROOT/third_party/slang
if [ ! -x "$SLANG/bin/slangc" ]; then
  mkdir -p "$SLANG"
  curl -sSfL -o "$SLANG/slang.tgz" https://github.com/shader-slang/slang/releases/download/v2026.23/slang-2026.23-linux-x86_64-glibc-2.27.tar.gz
  echo "776b27e88492f7a076996c6360249d78a49ac9cb052d01fd00e0b1d39f652a90  $SLANG/slang.tgz" | sha256sum -c -
  tar xzf "$SLANG/slang.tgz" -C "$SLANG"
fi
PATH="$SLANG/bin:$PATH"
command -v xxd >/dev/null || { echo "xxd is required" >&2; exit 1; }
PATH="$NDK/shader-tools/linux-x86_64:$PATH" "$CMAKE" -S "$SRC" -B "$ROOT/build/bcn" -G Ninja \
  -DCMAKE_MAKE_PROGRAM="$NINJA" -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_static \
  -DCMAKE_BUILD_TYPE=Release
PATH="$NDK/shader-tools/linux-x86_64:$PATH" "$NINJA" -C "$ROOT/build/bcn" -j"${JOBS:-4}" bcn_layer
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-unneeded -o "$OUT/libVkLayer_bcn.so" "$ROOT/build/bcn/libbcn_layer.so"
