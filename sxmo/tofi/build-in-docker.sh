#!/bin/sh
# Build the k93-patched tofi 0.9.1 for armv7 Alpine 3.24 (run on workhorse,
# docker plus binfmt arm):
#   git clone --branch v0.9.1 --depth 1 https://github.com/philj56/tofi.git
#   (cd tofi && git apply ../0001-tofi-touch.patch)
#   docker run --rm --platform linux/arm/v7 -v $PWD/tofi:/src \
#       -v $PWD/build-in-docker.sh:/build.sh alpine:3.24 sh /build.sh
# Result: tofi/build-armv7/tofi -> the k93's /usr/local/bin/tofi (stripped),
# with tofi-run and tofi-drun symlinks beside it. About 3 min under qemu.
set -e
apk add -q build-base meson ninja cairo-dev pango-dev harfbuzz-dev freetype-dev libxkbcommon-dev wayland-dev wayland-protocols scdoc musl-fts-dev file
cd /src
rm -rf build-armv7
meson setup build-armv7 --prefix=/usr/local --buildtype=release >/dev/null
ninja -C build-armv7
file build-armv7/tofi 2>/dev/null || true
