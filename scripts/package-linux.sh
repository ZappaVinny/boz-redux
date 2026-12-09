#!/usr/bin/env bash
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
arch="${BOZ_ARCH:-x86}" # x86, or x64 for the 64-bit build (build/linux-x64)
build="$here/build/linux-$arch"
stage="$build/package/BOZ-Redux"
rm -rf "$build/package"
mkdir -p "$stage"
cp "$build/bin/boz-redux" "$build/bin/codboz_s3e_loader" "$build/bin/codboz_apk_extract" "$stage/"
strip "$stage/boz-redux" "$stage/codboz_s3e_loader" "$stage/codboz_apk_extract"
cp -P "$build/bin/"libSDL2-2.0.so* "$build/bin/"libSDL2_mixer-2.0.so* "$build/bin/libboz_glshim.so" "$stage/"
cp "$here/packaging/linux/setup.sh" "$here/packaging/linux/run.sh" "$here/packaging/linux/add-to-menu.sh" "$here/packaging/linux/README.txt" "$stage/"
cp "$here/branding/icons/boz-redux-256.png" "$stage/boz-redux.png"
cp "$here/packaging/THIRD-PARTY.txt" "$stage/"
mkdir -p "$stage/gamedef" && cp -r "$here/gamedef/"*.toml "$here/gamedef/symbols" "$here/gamedef/console" "$here/gamedef/reflection" "$here/gamedef/events" "$stage/gamedef/"
# files.txt: every file the package owns, which the launcher's updates replace (and nothing else).
(cd "$stage" && { find . \( -type f -o -type l \) | sed 's|^\./||'; echo files.txt; } | sort -u > files.txt)
(cd "$build/package" && tar -czf "BOZ-Redux-linux-$arch.tar.gz" BOZ-Redux)
echo "$build/package/BOZ-Redux-linux-$arch.tar.gz"
