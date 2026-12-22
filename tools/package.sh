#!/bin/sh
# Batch 17 packaging.  Builds three artefacts in dist/:
#   incoming-decomp-0.1.0-source.tar.gz   clean-room source
#   incoming-decomp-0.1.0-linux-x86_64.tar.gz  binary + docs
#   incoming-decomp-0.1.0-windows-x86_64.zip   exe + SDL2.dll
# Retail data/assets NEVER enter a package: the audit at
# the end lists every shipped file and fails on data/,
# images, census/evidence exports, or retail binaries.
#
# Windows build needs the official SDL2 mingw devel
# tarball.  Durable local copy (batch 65, gitignored):
#   .mingw-root/SDL2-2.30.9/x86_64-w64-mingw32
# with the tarball beside it and the mingw toolchain
# extracted under .mingw-root/usr (from cached apt
# .debs; see TOOLS.md batch 65).  SDL2_MINGW overrides.
# Without either the Windows zip is skipped (named).
set -eu
cd "$(dirname "$0")/.."
VERSION=0.1.0
DIST=dist
rm -rf "$DIST"
mkdir -p "$DIST"

echo "== linux build =="
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build -j4 >/dev/null
./build/incoming --version

stage() { rm -rf "$DIST/$1"; mkdir -p "$DIST/$1"; }

echo "== source package =="
SRC=incoming-decomp-$VERSION-source
stage "$SRC"
cp -r src include tests cmake ledger "$DIST/$SRC/"
mkdir -p "$DIST/$SRC/docs" "$DIST/$SRC/tools"
cp docs/*.md "$DIST/$SRC/docs/"
cp tools/*.py tools/*.java tools/package.sh "$DIST/$SRC/tools/"
cp CMakeLists.txt README.md README-PLAY.md TOOLS.md \
   LICENSE .gitignore "$DIST/$SRC/"
tar -C "$DIST" -czf "$DIST/$SRC.tar.gz" "$SRC"

echo "== linux binary package =="
LIN=incoming-decomp-$VERSION-linux-x86_64
stage "$LIN"
cp build/incoming README-PLAY.md LICENSE "$DIST/$LIN/"
tar -C "$DIST" -czf "$DIST/$LIN.tar.gz" "$LIN"

echo "== windows package =="
# Durable defaults so a VM restart (which loses /tmp
# and system packages) cannot silently drop the zip.
if [ -z "${SDL2_MINGW:-}" ] && \
   [ -f .mingw-root/SDL2-2.30.9/x86_64-w64-mingw32/bin/SDL2.dll ]; then
    SDL2_MINGW="$PWD/.mingw-root/SDL2-2.30.9/x86_64-w64-mingw32"
fi
if ! command -v x86_64-w64-mingw32-gcc >/dev/null && \
   [ -x .mingw-root/usr/bin/x86_64-w64-mingw32-gcc ]; then
    PATH="$PWD/.mingw-root/usr/bin:$PATH"
    export PATH
fi
if [ -n "${SDL2_MINGW:-}" ] && [ -f "$SDL2_MINGW/bin/SDL2.dll" ]; then
    cmake -S . -B build-win \
        -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake \
        -DCMAKE_BUILD_TYPE=Release \
        -DSDL2_DIR="$SDL2_MINGW/lib/cmake/SDL2" >/dev/null
    cmake --build build-win -j4 --target incoming >/dev/null
    WIN=incoming-decomp-$VERSION-windows-x86_64
    stage "$WIN"
    cp build-win/incoming.exe "$SDL2_MINGW/bin/SDL2.dll" \
       README-PLAY.md LICENSE "$DIST/$WIN/"
    # SDL2 is zlib-licensed; ship its licence with the DLL.
    for lic in "$SDL2_MINGW/../COPYING.txt" \
               "$SDL2_MINGW/share/licenses/SDL2/LICENSE.txt"; do
        [ -f "$lic" ] && cp "$lic" "$DIST/$WIN/LICENSE-SDL2.txt"
    done
    (cd "$DIST" && zip -qr "$WIN.zip" "$WIN")
else
    echo "SKIP windows zip: set SDL2_MINGW to the unpacked" \
         "SDL2-devel mingw tree (see cmake/mingw-w64.cmake)"
fi

echo "== audit: every shipped file =="
find "$DIST" -type f ! -name '*.tar.gz' ! -name '*.zip' \
    | sort
echo "== audit: forbidden content check =="
if find "$DIST" \( -path '*/data/*' -o -name '*.ppm' \
        -o -name '*.png' -o -name '*.ian' -o -name '*.mdl' \
        -o -name '*.odl' -o -name '*.wdl' -o -name '*.wav' \
        -o -name '*.ogg' -o -path '*ghidra*' \
        -o -name 'setup_*.exe' \) | grep .; then
    echo "FAIL: retail/derived content in package" >&2
    exit 1
fi
# The only .exe allowed is our own incoming.exe.
find "$DIST" -name '*.exe' ! -name 'incoming.exe' | grep . \
    && { echo "FAIL: foreign exe" >&2; exit 1; } || true
echo "audit clean"
ls -la "$DIST"/*.tar.gz "$DIST"/*.zip 2>/dev/null
sha256sum "$DIST"/*.tar.gz "$DIST"/*.zip 2>/dev/null
