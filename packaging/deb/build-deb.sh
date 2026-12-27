#!/usr/bin/env bash
# Verpakt een voorbereide DaisyLinux-runtime als zelfstandig Debian-pakket.
#
# De runtime heeft dezelfde indeling als de AppDir van de AppImage:
#   usr/bin/daisyplayer
#   usr/libexec/QtWebEngineProcess
#   usr/lib/*.so*
#   usr/plugins/...
#   usr/resources/...
#   usr/translations/qtwebengine_locales/...
#
# De runtime wordt onder /usr/lib/daisylinux geïnstalleerd. /usr/bin/daisyplayer
# is een relatieve symlink naar de launcher in die map. De launcher zet de
# zoekpaden naar de gebundelde Qt-, FFmpeg- en libarchive-bibliotheken; alleen
# glibc en de GPU-stack (Mesa/EGL/GBM) komen van het systeem.
#
# Gebruik:
#   packaging/deb/build-deb.sh
#   packaging/deb/build-deb.sh --runtime build/deb/runtime --output dist/DaisyLinux-1.0.0-amd64.deb
#
# Zie packaging/deb/README.md voor het bouwen van de runtime.

set -Eeuo pipefail

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
ROOT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd)

PACKAGE_NAME="daisylinux"
APP_NAME="DaisyLinux"
RUNTIME_DIR="${RUNTIME_DIR:-$ROOT_DIR/build/deb/runtime}"
OUTPUT=""
VERSION=""
REVISION="${REVISION:-5}"
ARCH="${ARCH:-}"
DEPENDS_OVERRIDE="${DEPENDS:-}"

DEFAULT_DEPENDS="libc6 (>= 2.35), libstdc++6 (>= 12), libgcc-s1, libasound2, libgl1, libegl1, libgles2, libdrm2, libgbm1, libgl1-mesa-dri, libx11-6, libxext6, libxfixes3, libxrandr2, libxrender1, libxi6, libxcomposite1, libxcursor1, libxdamage1, libxtst6, libxkbcommon0, libxkbcommon-x11-0, libwayland-client0, libwayland-cursor0, libwayland-egl1, libwayland-server0, xkb-data, ffmpeg, curl"

log() { printf '[deb] %s\n' "$*" >&2; }
die() { printf '[deb] FOUT: %s\n' "$*" >&2; exit 1; }

usage() {
    cat <<EOF
Gebruik: $(basename "$0") [opties]

Opties:
  --runtime MAP       Voorbereide runtime (standaard: $ROOT_DIR/build/deb/runtime)
  --output BESTAND    Pad van het .deb-pakket (standaard: dist/$APP_NAME-<versie>-<arch>.deb)
  --version VERSIE    Upstreamversie (standaard: uit Cargo.toml)
  --revision REVISIE  Debian-revisie (standaard: $REVISION)
  --arch ARCH         Debian-architectuur (standaard: van de bouwhost, bijvoorbeeld amd64)
  -h, --help          Toon deze hulp

Omgevingsvariabelen:
  RUNTIME_DIR         Zelfde als --runtime
  DEPENDS             Overschrijf de Depends-regel uit het controlbestand
  REVISION            Zelfde als --revision

De runtime moet gebouwd zijn tegen een glibc die niet nieuwer is dan die van de
oudste ondersteunde distributie (voor Debian 12 en Ubuntu 22.04: glibc 2.36).
EOF
}

abs_path() {
    case "$1" in
        /*) printf '%s\n' "$1" ;;
        *) printf '%s/%s\n' "$PWD" "$1" ;;
    esac
}

while (($#)); do
    case "$1" in
        --runtime)
            (($# >= 2)) || die "--runtime vereist een map"
            RUNTIME_DIR=$2
            shift
            ;;
        --runtime=*) RUNTIME_DIR=${1#*=} ;;
        --output)
            (($# >= 2)) || die "--output vereist een bestandspad"
            OUTPUT=$2
            shift
            ;;
        --output=*) OUTPUT=${1#*=} ;;
        --version)
            (($# >= 2)) || die "--version vereist een versie"
            VERSION=$2
            shift
            ;;
        --version=*) VERSION=${1#*=} ;;
        --revision)
            (($# >= 2)) || die "--revision vereist een revisie"
            REVISION=$2
            shift
            ;;
        --revision=*) REVISION=${1#*=} ;;
        --arch)
            (($# >= 2)) || die "--arch vereist een architectuur"
            ARCH=$2
            shift
            ;;
        --arch=*) ARCH=${1#*=} ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            usage >&2
            die "Onbekende optie: $1"
            ;;
    esac
    shift
done

RUNTIME_DIR=$(abs_path "$RUNTIME_DIR")

# ---------------------------------------------------------------------------
# 1. Versie, architectuur en hulpmiddelen bepalen
# ---------------------------------------------------------------------------
if [[ -z "$VERSION" ]]; then
    VERSION=$(sed -n 's/^version = "\([^"]*\)"/\1/p' "$ROOT_DIR/Cargo.toml" | head -n 1)
fi
[[ -n "$VERSION" ]] || die "Kon de projectversie niet uit Cargo.toml lezen."

if [[ -z "$ARCH" ]]; then
    case "$(uname -m)" in
        x86_64|amd64) ARCH=amd64 ;;
        aarch64|arm64) ARCH=arm64 ;;
        *) die "Onbekende architectuur $(uname -m); geef --arch op." ;;
    esac
fi
case "$ARCH" in
    amd64|arm64) ;;
    *) die "Niet-ondersteunde Debian-architectuur: $ARCH (alleen amd64 en arm64)." ;;
esac
[[ "$REVISION" =~ ^[A-Za-z0-9.+~]+$ ]] || die "Ongeldige Debian-revisie: $REVISION"
[[ "$VERSION" =~ ^[A-Za-z0-9.+~]+$ ]] || die "Ongeldige versie: $VERSION"

DPKG_DEB="${DPKG_DEB:-$(command -v dpkg-deb || true)}"
[[ -n "$DPKG_DEB" ]] || die "dpkg-deb niet gevonden. Installeer dpkg of voer dit script uit in een Debian/Ubuntu-omgeving."

# ---------------------------------------------------------------------------
# 2. Runtime controleren
# ---------------------------------------------------------------------------
[[ -x "$RUNTIME_DIR/usr/bin/daisyplayer" ]] ||
    die "Runtime onvolledig: $RUNTIME_DIR/usr/bin/daisyplayer ontbreekt of is niet uitvoerbaar."
[[ -d "$RUNTIME_DIR/usr/lib" ]] ||
    die "Runtime onvolledig: $RUNTIME_DIR/usr/lib ontbreekt."
[[ -x "$RUNTIME_DIR/usr/libexec/QtWebEngineProcess" ]] ||
    die "Runtime onvolledig: $RUNTIME_DIR/usr/libexec/QtWebEngineProcess ontbreekt."
[[ -d "$RUNTIME_DIR/usr/plugins/platforms" ]] ||
    die "Runtime onvolledig: $RUNTIME_DIR/usr/plugins/platforms ontbreekt."
[[ -f "$RUNTIME_DIR/usr/resources/qtwebengine_resources.pak" ]] ||
    die "Runtime onvolledig: $RUNTIME_DIR/usr/resources/qtwebengine_resources.pak ontbreekt."
[[ -d "$RUNTIME_DIR/usr/translations/qtwebengine_locales" ]] ||
    die "Runtime onvolledig: $RUNTIME_DIR/usr/translations/qtwebengine_locales ontbreekt."

if [[ -z "$OUTPUT" ]]; then
    OUTPUT="$ROOT_DIR/dist/${APP_NAME}-${VERSION}-${ARCH}.deb"
else
    OUTPUT=$(abs_path "$OUTPUT")
fi
mkdir -p "$(dirname -- "$OUTPUT")"

# ---------------------------------------------------------------------------
# 3. Pakketboom samenstellen
# ---------------------------------------------------------------------------
WORK_DIR="$ROOT_DIR/build/deb/package"
PKG_ROOT="$WORK_DIR/root"
DAISY_DIR="$PKG_ROOT/usr/lib/daisylinux"

log "Pakketboom voorbereiden: $PKG_ROOT"
rm -rf "$PKG_ROOT"
install -d "$PKG_ROOT/DEBIAN" \
    "$DAISY_DIR/bin" "$DAISY_DIR/lib" "$DAISY_DIR/libexec" \
    "$DAISY_DIR/plugins" "$DAISY_DIR/resources" "$DAISY_DIR/translations" \
    "$PKG_ROOT/usr/bin" "$PKG_ROOT/usr/share/applications" \
    "$PKG_ROOT/usr/share/icons/hicolor/scalable/apps" \
    "$PKG_ROOT/usr/share/icons/hicolor/256x256/apps" \
    "$PKG_ROOT/usr/share/doc/$PACKAGE_NAME"

install -m 0755 "$RUNTIME_DIR/usr/bin/daisyplayer" "$DAISY_DIR/bin/daisyplayer"
# Extra hulpprogramma's in usr/bin (bijvoorbeeld meegebundelde ffmpeg/ffprobe)
# komen naast de applicatie in bin/ terecht.
find "$RUNTIME_DIR/usr/bin" -maxdepth 1 -type f ! -name daisyplayer -exec install -m 0755 {} "$DAISY_DIR/bin/" \;
cp -a "$RUNTIME_DIR/usr/lib/." "$DAISY_DIR/lib/"
cp -a "$RUNTIME_DIR/usr/libexec/." "$DAISY_DIR/libexec/"
cp -a "$RUNTIME_DIR/usr/plugins/." "$DAISY_DIR/plugins/"
cp -a "$RUNTIME_DIR/usr/resources/." "$DAISY_DIR/resources/"
cp -a "$RUNTIME_DIR/usr/translations/." "$DAISY_DIR/translations/"
if [[ -d "$RUNTIME_DIR/usr/qml" ]]; then
    mkdir -p "$DAISY_DIR/qml"
    cp -a "$RUNTIME_DIR/usr/qml/." "$DAISY_DIR/qml/"
fi

install -m 0755 "$SCRIPT_DIR/daisyplayer-launcher.sh" "$DAISY_DIR/daisyplayer-launcher"
ln -s ../lib/daisylinux/daisyplayer-launcher "$PKG_ROOT/usr/bin/daisyplayer"

# Desktopintegratie.
install -m 0644 "$ROOT_DIR/packaging/daisyplayer.desktop" \
    "$PKG_ROOT/usr/share/applications/daisyplayer.desktop"
install -m 0644 "$ROOT_DIR/packaging/icons/daisyplayer.svg" \
    "$PKG_ROOT/usr/share/icons/hicolor/scalable/apps/daisyplayer.svg"
install -m 0644 "$ROOT_DIR/packaging/appimage/daisyplayer.png" \
    "$PKG_ROOT/usr/share/icons/hicolor/256x256/apps/daisyplayer.png"

# Documentatie.
install -m 0644 "$ROOT_DIR/README.md" "$PKG_ROOT/usr/share/doc/$PACKAGE_NAME/README.md"
install -m 0644 "$ROOT_DIR/docs/gebruikershandleiding.md" \
    "$PKG_ROOT/usr/share/doc/$PACKAGE_NAME/gebruikershandleiding.md"
install -m 0644 "$SCRIPT_DIR/copyright" "$PKG_ROOT/usr/share/doc/$PACKAGE_NAME/copyright"
gzip -9n -c "$SCRIPT_DIR/changelog" > "$PKG_ROOT/usr/share/doc/$PACKAGE_NAME/changelog.Debian.gz"
chmod 0644 "$PKG_ROOT/usr/share/doc/$PACKAGE_NAME/changelog.Debian.gz"

# Rechten normaliseren: bibliotheken en plugins leesbaar, hulpprogramma's uitvoerbaar.
find "$DAISY_DIR/lib" -type f -name '*.so*' -exec chmod 0644 {} +
find "$DAISY_DIR/plugins" -type f -name '*.so' -exec chmod 0644 {} +
chmod 0755 "$DAISY_DIR/libexec/QtWebEngineProcess"

# ---------------------------------------------------------------------------
# 4. Debian-metadata
# ---------------------------------------------------------------------------
INSTALLED_SIZE=$(du -sk --exclude=DEBIAN "$PKG_ROOT" | cut -f1)
DEPENDS_VALUE="${DEPENDS_OVERRIDE:-$DEFAULT_DEPENDS}"

cat > "$PKG_ROOT/DEBIAN/control" <<EOF
Package: $PACKAGE_NAME
Version: $VERSION-$REVISION
Section: sound
Priority: optional
Architecture: $ARCH
Maintainer: Simon de Waal <simondewaal1980@users.noreply.github.com>
Installed-Size: $INSTALLED_SIZE
Depends: $DEPENDS_VALUE
Recommends: fonts-dejavu-core
Homepage: https://github.com/simondewaal1980/DaisyLinux
Description: accessible offline DAISY 2.02 player
 DaisyLinux is an accessible offline DAISY 2.02 player for Linux. It offers
 text synchronisation, navigation by heading and page, manual and automatic
 bookmarks, a sleep timer, configurable time jumps, a library with cover
 management, and an integrated web browser for downloading books.
 .
 The package bundles the Qt/QML runtime in /usr/lib/daisylinux and
 provides the daisyplayer executable, desktop entry and icons. Audio
 decoding and HTTPS downloads use ffmpeg/ffprobe and curl.
EOF

cat > "$PKG_ROOT/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e

refresh_caches() {
    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database -q /usr/share/applications >/dev/null 2>&1 || true
    fi
    if command -v gtk-update-icon-cache >/dev/null 2>&1; then
        gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor >/dev/null 2>&1 || true
    fi
}

case "${1:-}" in
    configure) refresh_caches ;;
esac
exit 0
EOF

cat > "$PKG_ROOT/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e

refresh_caches() {
    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database -q /usr/share/applications >/dev/null 2>&1 || true
    fi
    if command -v gtk-update-icon-cache >/dev/null 2>&1; then
        gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor >/dev/null 2>&1 || true
    fi
}

case "${1:-}" in
    remove|purge) refresh_caches ;;
esac
exit 0
EOF

chmod 0755 "$PKG_ROOT/DEBIAN/postinst" "$PKG_ROOT/DEBIAN/postrm"

(cd "$PKG_ROOT" && find . -path ./DEBIAN -prune -o -type f -print0 | LC_ALL=C sort -z |
    xargs -0 md5sum > DEBIAN/md5sums)
chmod 0644 "$PKG_ROOT/DEBIAN/md5sums"

# ---------------------------------------------------------------------------
# 5. Pakket bouwen
# ---------------------------------------------------------------------------
BUILD_ARGS=(-Zxz --build "$PKG_ROOT" "$OUTPUT")
if "$DPKG_DEB" --help 2>&1 | grep -q -- '--root-owner-group'; then
    BUILD_ARGS=(--root-owner-group "${BUILD_ARGS[@]}")
elif command -v fakeroot >/dev/null 2>&1; then
    DPKG_DEB="fakeroot $DPKG_DEB"
else
    die "dpkg-deb ondersteunt --root-owner-group niet en fakeroot ontbreekt."
fi

log "Debian-pakket bouwen: $OUTPUT"
rm -f "$OUTPUT"
# shellcheck disable=SC2086
$DPKG_DEB "${BUILD_ARGS[@]}"
chmod 0644 "$OUTPUT"

dpkg-deb --info "$OUTPUT" >&2
log "Klaar: $OUTPUT ($(du -h "$OUTPUT" | cut -f1))"
printf '%s\n' "$OUTPUT"
