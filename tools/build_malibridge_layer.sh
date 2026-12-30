#!/bin/sh
# Build MaliBridge's Vulkan layer (GPL-3.0, pinned) as libVkLayer_malibridge_compat.so.
# Usage: build_malibridge_layer.sh NDK OUTDIR CMAKE NINJA
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
NDK=$1; OUT=$2; CMAKE=$3; NINJA=$4
SRC=$ROOT/third_party/malibridge
REV=e1728682838d
if [ ! -d "$SRC" ]; then
  git clone -q https://github.com/ASEbrahim/MaliBridge "$SRC"
fi
git -C "$SRC" checkout -q $REV
"$CMAKE" -S "$SRC" -B "$ROOT/build/malibridge" -G Ninja \
  -DCMAKE_MAKE_PROGRAM="$NINJA" -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_static \
  -DCMAKE_BUILD_TYPE=Release
"$NINJA" -C "$ROOT/build/malibridge" -j"${JOBS:-4}" VkLayer_malibridge_compat
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-unneeded \
  -o "$OUT/libVkLayer_malibridge_compat.so" "$ROOT/build/malibridge/libVkLayer_malibridge_compat.so"
