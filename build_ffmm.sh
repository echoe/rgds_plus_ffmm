#!/bin/bash
# Build ffmm for the handheld (aarch64, in podman) and pack a ports zip.
#   ./build_ffmm.sh        -> dist/ffmm-ports.zip   (unzip into the device's ports folder)
#   ./build_ffmm.sh host   -> dist/ffmm-host        (desktop test build; call this directly to run on desktop.)
# IMAGE: any Debian/Ubuntu image for the target CPU. We use a portmaster target.
# PLATFORM: linux/arm64 (default, most handhelds); linux/amd64 for x86 devices (then set IMAGE to an x86_64 image).
set -e
cd "$(dirname "$0")"
IMAGE=${IMAGE:-ghcr.io/monkeyx-net/portmaster-build-templates/portmaster-builder:aarch64-latest}
mkdir -p dist
if [ "$1" = host ]; then
  g++ -O2 -std=c++17 -Wall -pthread ffmm.cpp $(sdl2-config --cflags --libs) -o dist/ffmm-host
  echo "built dist/ffmm-host  (try: dist/ffmm-host --window 640x480)"; exit 0
fi
rm -rf dist/pkg && mkdir -p dist/pkg/ffmm
podman run --rm --platform "${PLATFORM:-linux/arm64}" -v "$PWD":/src:Z -w /src "$IMAGE" bash -c '
  command -v sdl2-config >/dev/null || { apt-get update -qq && apt-get install -y -qq libsdl2-dev g++; }
  g++ -O2 -std=c++17 -Wall -pthread ffmm.cpp $(sdl2-config --cflags --libs) -o dist/pkg/ffmm/ffmm'
# --- run script for handhelds ---
cp FFMM.sh dist/pkg/
# --- add metadata ---
for f in screenshot.png screenshot.jpg cover.png cover.jpg port.json gameinfo.xml README.md; do
  [ -f "$f" ] && cp -f "$f" dist/pkg/ffmm/
done
[ -f gamecontrollerdb.txt ] && cp gamecontrollerdb.txt dist/pkg/ffmm/
( cd dist/pkg && rm -f ../ffmm-ports.zip && zip -qr ../ffmm-ports.zip FFMM.sh ffmm )
echo "built dist/ffmm-ports.zip"
