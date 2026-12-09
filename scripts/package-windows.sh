#!/usr/bin/env bash
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
arch="${BOZ_ARCH:-x86}" # x86, or x64 for the 64-bit build (build/windows-x64)
export BOZ_ARCH="$arch"
build="$here/build/windows-$arch"
stage="$build/package/BOZ-Redux"
rm -rf "$build/package"
mkdir -p "$stage"
cp "$build/bin/boz-redux.exe" "$build/bin/codboz_s3e_loader.exe" "$build/bin/codboz_apk_extract.exe" "$build/bin/SDL2.dll" "$build/bin/SDL2_mixer.dll" "$build/bin/boz_glshim.dll" "$stage/"
# Cross toolchains prefix strip; an MSYS2 MINGW32 shell on Windows has it as plain strip.
if [ "$arch" = x64 ]; then cross=x86_64-w64-mingw32; else cross=i686-w64-mingw32; fi
strip_tool="$(command -v $cross-strip || command -v strip)"
"$strip_tool" "$stage/boz-redux.exe" "$stage/codboz_s3e_loader.exe" "$stage/codboz_apk_extract.exe"
cp "$here/packaging/windows/README.txt" "$stage/"
cp "$here/packaging/windows/setup.bat" "$here/packaging/windows/run.bat" "$stage/"
# ANGLE (Direct3D 11) next to the game is the default renderer; Mesa (software, Direct3D 12 or
# Vulkan through zink) lives in mesa\ for the renderer setting.
"$here/scripts/fetch-angle-windows.sh"
cp "$build/angle/"*.dll "$stage/"
cp "$build/angle/LICENSES.chromium.html" "$stage/ANGLE-LICENSES.html"
"$here/scripts/fetch-mesa-windows.sh"
mkdir -p "$stage/mesa"
cp "$build/mesa/"*.dll "$stage/mesa/"
cp "$here/packaging/THIRD-PARTY.txt" "$stage/"
mkdir -p "$stage/gamedef" && cp -r "$here/gamedef/"*.toml "$here/gamedef/symbols" "$here/gamedef/console" "$here/gamedef/reflection" "$here/gamedef/events" "$stage/gamedef/"
# files.txt: every file the package owns, which the launcher's updates replace (and nothing else).
(cd "$stage" && { find . -type f | sed 's|^\./||'; echo files.txt; } | sort -u > files.txt)
for f in "$here/packaging/windows/"*.bat "$here/packaging/windows/README.txt" "$here/packaging/THIRD-PARTY.txt"; do sed -i 's/$/\r/' "$stage/$(basename "$f")"; done
(cd "$build/package" && rm -f "BOZ-Redux-windows-$arch.zip" && zip -qr "BOZ-Redux-windows-$arch.zip" BOZ-Redux)
echo "$build/package/BOZ-Redux-windows-$arch.zip"
