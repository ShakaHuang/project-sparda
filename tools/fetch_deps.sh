#!/bin/sh
# Fetch the pinned third-party sources used by the build into third_party/ (never committed):
#   - dxvk-native (zlib, Direct3D 11 -> Vulkan) at tag native-1.9.2b
#   - SDL 3.2.12 (zlib, Android window/input/gamepad/audio)
#   - libadrenotools (BSD-2-Clause, custom Vulkan driver loader)
#   - Mesa Turnip v26.0.0-R8 GMEM (MIT, Adreno 6xx/7xx Vulkan driver)
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
TP=$ROOT/third_party

DXVK_REPO=https://github.com/Joshua-Ashton/dxvk-native.git
DXVK_TAG=native-1.9.2b

mkdir -p "$TP/dl"
cd "$TP"
get() { [ -s "$2" ] || curl -fsSL -o "$2" "$1"; }

if [ ! -d dxvk-native/.git ]; then
  git clone -q --depth 1 --recursive --branch "$DXVK_TAG" "$DXVK_REPO" dxvk-native
  echo "dxvk-native $DXVK_TAG"
fi

if [ ! -d dxvk-gplall/.git ]; then
  git clone -q --depth 1 --recursive --branch GPLALL-master-2.6.9 https://github.com/Digger1955/dxvk-gplall.git dxvk-gplall
  echo "dxvk-gplall GPLALL-master-2.6.9"
fi

# DXVK MaliBridge 3.2 (zlib): no public git repo, pinned source tarball is
# hosted on this repo's GitHub Releases and verified by SHA-256.
if [ ! -d dxvk-malibridge/dxvk-malibridge-3.2-f7895bd/src/dxvk ]; then
  echo "fetch dxvk-malibridge 3.2 f7895bd"
  get https://github.com/ShakaHuang/project-sparda/releases/download/deps-malibridge-3.2/dxvk-malibridge-3.2-f7895bd-src.tar.gz dl/dxvk-malibridge-3.2-f7895bd-src.tar.gz
  echo "538cd77af2545734f561e015a39ac8f821a145df5e852a19afbb8dd00a5ef494  dl/dxvk-malibridge-3.2-f7895bd-src.tar.gz" | sha256sum -c -
  mkdir -p dxvk-malibridge
  tar xzf dl/dxvk-malibridge-3.2-f7895bd-src.tar.gz -C dxvk-malibridge
fi

[ -d SDL3-3.2.12 ] || {
  get https://github.com/libsdl-org/SDL/releases/download/release-3.2.12/SDL3-3.2.12.tar.gz dl/SDL3-3.2.12.tar.gz
  tar xzf dl/SDL3-3.2.12.tar.gz
}

if [ ! -f libadrenotools/CMakeLists.txt ]; then
  echo "fetch libadrenotools"
  git clone -q --depth 1 --recursive https://github.com/bylaws/libadrenotools.git libadrenotools
fi

if [ ! -f turnip/libvulkan_turnip.so ]; then
  echo "fetch Mesa Turnip v26.0.0-R8 GMEM"
  mkdir -p turnip
  TMPZIP=$(mktemp "${TMPDIR:-/tmp}/turnip.XXXXXX.zip")
  if curl -fsSL -o "$TMPZIP" "https://github.com/K11MCH1/AdrenoToolsDrivers/releases/download/v26.0.0-rc08/Turnip_v26.0.0_R8_Gmem.zip"; then
    python3 -c 'import zipfile, sys; z=zipfile.ZipFile(sys.argv[1]); n=[x for x in z.namelist() if x.endswith(".so")][0]; open(sys.argv[2],"wb").write(z.read(n))' "$TMPZIP" turnip/libvulkan_turnip.so
  else
    echo "warning: could not fetch Turnip ZIP; building without bundled Turnip"
  fi
  rm -f "$TMPZIP"
fi

mkdir -p stb
get https://raw.githubusercontent.com/nothings/stb/master/stb_vorbis.c stb/stb_vorbis.c

echo "third_party ready"
for p in "$ROOT"/patches/dxvk-native/*.patch; do
  git -C "$TP/dxvk-native" apply --check "$p" 2>/dev/null && git -C "$TP/dxvk-native" apply "$p" && echo "applied $p" || true
done
for p in "$ROOT"/patches/dxvk-gplall/*.patch; do
  git -C "$TP/dxvk-gplall" apply --check "$p" 2>/dev/null && git -C "$TP/dxvk-gplall" apply "$p" && echo "applied $p" || true
done
