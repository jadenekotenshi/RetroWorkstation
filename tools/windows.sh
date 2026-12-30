#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Makes build-win/RetroWorkstation, a folder that runs on a Windows PC without MSYS2.
# Run it in the UCRT64 shell of MSYS2 (https://www.msys2.org) with these packages, each
# with mingw-w64-ucrt-x86_64- before it: gcc cmake ninja qt6-base zstd
set -e
cd "$(dirname "$0")/.."
out=build-win/RetroWorkstation
cmake -S . -B build-win/cmake -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-win/cmake --target RetroWorkstation
rm -rf "$out"
mkdir -p "$out/platforms" "$out/styles" "$out/licenses"
cp build-win/cmake/RetroWorkstation.exe COPYING "$out/"
strip "$out/RetroWorkstation.exe"
plugins=$(qmake6 -query QT_INSTALL_PLUGINS)
cp "$plugins/platforms/qwindows.dll" "$out/platforms/"
cp "$plugins"/styles/*.dll "$out/styles/"
cp packaging/licenses/*.txt "$out/licenses/"
# every library that comes from MSYS2 rather than Windows, with its licence
for f in "$out"/*.exe "$out"/*/*.dll; do ldd "$f"; done | awk '$3 ~ /^\/ucrt64\//{print $3}' | sort -u |
while read -r dll; do
    cp "$dll" "$out/"
    pkg=$(pacman -Qqo "$dll")
    name=${pkg#mingw-w64-ucrt-x86_64-}
    if [ -d "/ucrt64/share/licenses/$name" ]; then
        cp -r "/ucrt64/share/licenses/$name" "$out/licenses/"
    else                                        # ICU has it elsewhere
        mkdir -p "$out/licenses/$name"
        cp $(pacman -Qlq "$pkg" | grep -E '/(LICEN[CS]E|COPYING)[^/]*$') "$out/licenses/$name/"
    fi
    pacman -Q "$pkg"
done | sort -u > "$out/licenses/packages.txt"
echo "The libraries come from MSYS2; sources: https://packages.msys2.org" >> "$out/licenses/packages.txt"
version=$(sed -n 's/^project(RetroWorkstation VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
rm -f build-win/*.zip
(cd build-win && /c/Windows/System32/tar.exe -a -c -f "RetroWorkstation-$version-windows-x64.zip" RetroWorkstation)
ls -l build-win/*.zip
