#!/usr/bin/env bash
# Builds the Linchange desktop client install tree into a package artifact.
#
# Usage: admin/linchange/package.sh <tgz|deb|arch> [build-dir]
#
# The CMake build has already been configured and compiled. This script only
# stages `cmake --install` and wraps the tree in the target format; it never
# downloads anything.
set -euo pipefail

FORMAT=${1:-tgz}
BUILD_DIR=${2:-build}

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"

read_version() {
    awk '/^set\(MIRALL_VERSION_(MAJOR|MINOR|PATCH) / { v=$2; gsub(/\)$/, "", v); print v }' VERSION.cmake | paste -sd.
}

VERSION=${VERSION:-$(read_version)}
ARCH=$(uname -m)
STAGE=$(mktemp -d)
ARTIFACTS=${ARTIFACTS:-$ROOT/artifacts}
mkdir -p "$ARTIFACTS"

# The install prefix configured by CMake is /usr; DESTDIR makes the tree
# relocatable instead of writing to the build host's /usr.
DESTDIR="$STAGE" cmake --install "$BUILD_DIR" >/dev/null

# Keep the license with every artifact.
install -D -m 0644 COPYING "$STAGE/usr/share/doc/linchange-desktop/COPYING" 2>/dev/null || true

name="linchange-desktop-${VERSION}-${ARCH}"

case "$FORMAT" in
    tgz)
        (cd "$STAGE" && tar -czf "$ARTIFACTS/${name}.tar.gz" .)
        echo "$ARTIFACTS/${name}.tar.gz"
        ;;
    deb)
        mkdir -p "$STAGE/DEBIAN"
        cat >"$STAGE/DEBIAN/control" <<EOF
Package: linchange-desktop
Version: ${VERSION}
Section: utils
Priority: optional
Architecture: $(dpkg --print-architecture)
Maintainer: Linchange <admin@linchange.example>
Depends: libqt6core6, libqt6gui6, libqt6widgets6, libqt6network6, libqt6svg6, libqt6qml6, libqt6quick6, libqt6quickwidgets6, libqt6xml6, libqt6sql6, libqt6websockets6, libqt6keychain1, libkf6archive6, libkf6coreaddons6, libkf6dbusaddons6, libkdsingleapplication-qt6-1.0
Description: Linchange desktop file synchronisation client
 Linchange Desktop synchronises a Linchange drive over WebDAV, signing in
 with an application password. It is a fork of the Nextcloud desktop client
 adapted to linchange's WebDAV endpoint.
Homepage: https://github.com/linchange/linchange
License: GPL-3.0-or-later
EOF
        (cd "$STAGE" && dpkg-deb --build . "$ARTIFACTS/${name}.deb" >/dev/null)
        echo "$ARTIFACTS/${name}.deb"
        ;;
    arch)
        # pacman reads .PKGINFO, not the file name. The version field must carry
        # a package release (version-rel) and dependencies use the singular
        # "depend" key, one per line; a bare version or a "depends" key makes
        # libalpm reject the package.
        REL=1
        {
            echo "pkgname = linchange-desktop"
            echo "pkgver = ${VERSION}-${REL}"
            echo "pkgdesc = Linchange desktop file synchronisation client"
            echo "url = https://github.com/linchange/linchange"
            echo "builddate = $(date +%s)"
            echo "arch = ${ARCH}"
            echo "license = GPL-3.0-or-later"
            for dep in qt6-base qt6-svg qt6-declarative qt6-websockets qt6-tools qtkeychain-qt6 karchive kdsingleapplication; do
                echo "depend = $dep"
            done
            echo "provides = linchange-desktop"
        } >"$STAGE/.PKGINFO"
        (cd "$STAGE" && tar --zstd -cf "$ARTIFACTS/${name}-${REL}.pkg.tar.zst" .PKGINFO etc usr)
        echo "$ARTIFACTS/${name}-${REL}.pkg.tar.zst"
        ;;
    *)
        echo "package.sh: unknown format $FORMAT (tgz, deb or arch)" >&2
        exit 2
        ;;
esac

rm -rf "$STAGE"
