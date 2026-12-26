#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Makes a RetroWorkstation.app that runs without Homebrew or the source folder, and a
# disk image of it, in build-app/. Set SIGN_ID to sign with a certificate of yours.
set -euo pipefail
cd "$(dirname "$0")/.."
out=build-app
app=$out/RetroWorkstation.app
brew=$(brew --prefix)
plugins=$("$brew/bin/qmake6" -query QT_INSTALL_PLUGINS)

# As old a macOS as Qt itself allows, rather than the one of this Mac.
target=$(vtool -show-build "$brew/opt/qtbase/lib/QtCore.framework/QtCore" | awk '/minos/{print $2; exit}')
cmake -S . -B $out/cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET="$target" -DCMAKE_PREFIX_PATH="$brew"
cmake --build $out/cmake --target RetroWorkstation
rm -rf "$app"
cp -R $out/cmake/RetroWorkstation.app "$app"

# Only the two plugins a Widgets program needs, not every image format Homebrew has.
mkdir -p "$app/Contents/PlugIns/platforms" "$app/Contents/PlugIns/styles"
cp "$plugins/platforms/libqcocoa.dylib" "$app/Contents/PlugIns/platforms/"
cp "$plugins/styles/libqmacstyle.dylib" "$app/Contents/PlugIns/styles/"
chmod -R u+w "$app"
printf '[Paths]\nPlugins = PlugIns\n' > "$app/Contents/Resources/qt.conf"
cp COPYING "$app/Contents/Resources/"
"$brew/bin/macdeployqt" "$app" -no-plugins -verbose=1 -libpath="$brew/lib" \
    -executable="$app/Contents/PlugIns/platforms/libqcocoa.dylib" \
    -executable="$app/Contents/PlugIns/styles/libqmacstyle.dylib"

# Nothing may still point at Homebrew, and the oldest macOS is that of the newest part.
oldest=14.0
while IFS= read -r f; do
    file -b "$f" | grep -q Mach-O || continue
    id=$(otool -D "$f" | tail -n +2)
    [[ $id == /* ]] && install_name_tool -id "@rpath/${f#*/Frameworks/}" "$f" 2>/dev/null
    if otool -L "$f" | tail -n +2 | grep -E "$brew|/usr/local/|/opt/"; then
        echo "error: $f still uses the libraries above" >&2
        exit 1
    fi
    otool -l "$f" | awk '/LC_RPATH/{r=1} r&&/ path /{print $2; r=0}' | grep '^/' | sort -u |
        while IFS= read -r r; do install_name_tool -delete_rpath "$r" "$f" 2>/dev/null; done || true
    needs=$(vtool -show-build "$f" | awk '/minos/{print $2; exit}')
    oldest=$(printf '%s\n' "$oldest" "$needs" | sort -V | tail -1)
done < <(find "$app/Contents" -type f)
plutil -replace LSMinimumSystemVersion -string "$oldest" "$app/Contents/Info.plist"

codesign --force --deep --sign "${SIGN_ID:--}" "$app"
codesign --verify --deep --strict "$app"

version=$(plutil -extract CFBundleShortVersionString raw "$app/Contents/Info.plist")
dmg=$out/RetroWorkstation-$version-$(uname -m).dmg
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
cp -R "$app" "$stage/"
ln -s /Applications "$stage/Applications"
hdiutil create -quiet -ov -volname RetroWorkstation -srcfolder "$stage" -format UDZO "$dmg"
echo "$app ($(du -sh "$app" | cut -f1 | tr -d ' '), macOS $oldest or newer, $(uname -m))"
echo "$dmg"
