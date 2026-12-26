#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Makes a RetroWorkstation.app that runs without Homebrew or the source folder, and a
# disk image of it, in build-app/. Set SIGN_ID to sign with a certificate of yours.
set -euo pipefail
cd "$(dirname "$0")/.."
out=build-app
# Spotlight and Launchpad skip .noindex folders, so these are not listed beside the installed app.
app=$out/app.noindex/RetroWorkstation.app
mkdir -p "$(dirname "$app")"
brew=$(brew --prefix)
plugins=$("$brew/bin/qmake6" -query QT_INSTALL_PLUGINS)

# As old a macOS as Qt itself allows, rather than the one of this Mac.
target=$(vtool -show-build "$brew/opt/qtbase/lib/QtCore.framework/QtCore" | awk '/minos/{print $2; exit}')
cmake -S . -B $out/cmake.noindex -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET="$target" -DCMAKE_PREFIX_PATH="$brew"
cmake --build $out/cmake.noindex --target RetroWorkstation
rm -rf "$app"
cp -R $out/cmake.noindex/RetroWorkstation.app "$app"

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

# The licences of Qt and the other libraries ask for their texts, and where to get the source.
lic="$app/Contents/Resources/licenses"
mkdir -p "$lic"
cp packaging/licenses/*.txt "$lic/"
bin_of() { if [ -d "$1" ]; then echo "$1/$(basename "$1" .framework)"; else echo "$1"; fi; }
uuid() { dwarfdump --uuid "$(bin_of "$1")" | awk '{print $2}' | sort | tr '\n' ' '; }
kegs=$(for f in "$app"/Contents/Frameworks/*; do
    n=$(basename "$f")
    id=$(uuid "$f")
    from=
    for c in "$brew"/opt/*/lib/"$n"; do         # the same name can be in several, such as Qt 5 and 6
        if [ -e "$c" ] && [ "$(uuid "$c")" = "$id" ]; then from=$c; break; fi
    done
    [ -n "$from" ] || { echo "error: where is $n from?" >&2; exit 1; }
    realpath "$from" | sed -E 's|(.*/Cellar/[^/]+/[^/]+)/.*|\1|'
done | sort -u)
while IFS= read -r keg; do
    name=$(basename "$(dirname "$keg")")
    mkdir -p "$lic/$name"
    find "$keg/" -maxdepth 1 \( -iname 'licen[sc]e*' -o -iname 'copying*' -o -iname 'copyright*' -o -iname 'notice*' \) \
        -exec cp -L {} "$lic/$name/" \;
    find "$keg/" -path '*/share/qt/sbom/*.spdx' -exec cp -L {} "$lic/$name/" \;
    rmdir "$lic/$name" 2>/dev/null || true
done <<< "$kegs"
{
    echo "RetroWorkstation is under the GNU GPL, version 2 or later: see COPYING."
    echo "https://github.com/jadenekotenshi/RetroWorkstation"
    echo
    echo "This app also has these libraries, as built by Homebrew (https://brew.sh). Only the paths"
    echo "they find each other by were changed. Their licence texts are here or in the folder with"
    echo "their name."
    while IFS= read -r keg; do
        name=$(basename "$(dirname "$keg")")
        echo
        echo "$name $(basename "$keg")"
        python3 - "$keg/.brew/$name.rb" <<'PY'
import re, sys
s = open(sys.argv[1]).read()
print("  source: " + re.search(r'^  url "([^"]+)"', s, re.M)[1])
m = re.search(r'^  license (.+?)(?=\n\n|\n  \w)', s, re.M | re.S)
print("  licence: " + " ".join(m[1].split()))
PY
    done <<< "$kegs"
} > "$lic/README.txt"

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
