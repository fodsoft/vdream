#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

# Builds vdream-<version>-linux-x64.AppImage from a finished Release build.
#
#   installer/linux/appimage/build-appimage.sh <build dir> <version>
#
# Needs linuxdeploy and its Qt plugin (linuxdeploy-x86_64.AppImage and
# linuxdeploy-plugin-qt-x86_64.AppImage on PATH, or in $LINUXDEPLOY_DIR) and a Qt 6 install
# that qmake6 / $QMAKE points to.
set -euo pipefail

build=${1:?usage: build-appimage.sh <build dir> <version>}
version=${2:?usage: build-appimage.sh <build dir> <version>}
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
appdir=$(pwd)/AppDir
out=${OUTPUT_DIR:-$(pwd)}

if [ -n "${LINUXDEPLOY_DIR:-}" ]; then
	export PATH="$LINUXDEPLOY_DIR:$PATH"
fi
export QMAKE=${QMAKE:-$(command -v qmake6 || command -v qmake)}
export LINUXDEPLOY_OUTPUT_VERSION=$version
export VERSION=$version
export ARCH=x86_64

rm -rf "$appdir"
mkdir -p "$appdir/usr/bin" "$appdir/usr/share/icons/hicolor/256x256/apps" "$appdir/usr/share/metainfo"

for file in vdream vdcore vdupdater; do
	[ -f "$build/bin/$file" ] && install -m 755 "$build/bin/$file" "$appdir/usr/bin/$file"
done
[ -d "$build/bin/assets" ] && cp -r "$build/bin/assets" "$appdir/usr/bin/assets"
[ -f "$build/bin/manifest.sha256" ] && cp "$build/bin/manifest.sha256" "$appdir/usr/bin/"
install -m 644 "$here/../vdream.png" "$appdir/usr/share/icons/hicolor/256x256/apps/vdream.png"
install -m 644 "$here/../com.fodsoft.VDream.metainfo.xml" "$appdir/usr/share/metainfo/"

# The program looks for assets/ and the cores next to itself, so keep that layout.
linuxdeploy --appdir "$appdir" \
	--executable "$appdir/usr/bin/vdream" \
	--desktop-file "$here/../vdream.desktop" \
	--icon-file "$here/../vdream.png" \
	--plugin qt \
	--output appimage

mv ./V.Dream*.AppImage "$out/vdream-$version-linux-x64.AppImage"
echo "==> $out/vdream-$version-linux-x64.AppImage"
