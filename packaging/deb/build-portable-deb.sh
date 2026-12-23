#!/usr/bin/env bash
# Bouwt het draagbare Debian-pakket vanaf nul in een Ubuntu 22.04-container.
#
# Deze route levert het release-pakket voor Debian 12/13 en Ubuntu 22.04+:
#   * officiële Qt 6.8.3 (x86_64, gebouwd tegen glibc 2.28);
#   * FFmpeg 7.1.1 en libarchive 3.8.5, uit bron gebouwd in Ubuntu 22.04
#     (glibc 2.35), zodat het pakket op oudere distributies werkt;
#   * daisyplayer uit de huidige bronmap;
#   * verpakking met packaging/deb/build-deb.sh.
#
# Benodigd op de bouwhost: bash, docker, curl, tar, xz, python3 met venv/pip
# (voor aqtinstall) en dpkg-deb. De eerste bouw downloadt Qt (circa 1 GB) en
# slaat alles op in build/deb-cache; latere bouws hergebruiken die cache.
#
# Gebruik:
#   packaging/deb/build-portable-deb.sh
#   packaging/deb/build-portable-deb.sh --output dist/DaisyLinux-0.1.0-amd64.deb
#   QT_DIR=/pad/naar/qt/6.8.3/gcc_64 packaging/deb/build-portable-deb.sh
#
# Zie packaging/deb/README.md voor de eenvoudigere route met een bestaande runtime.

set -Eeuo pipefail

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
ROOT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd)

QT_VERSION=${QT_VERSION:-6.8.3}
FFMPEG_VERSION=${FFMPEG_VERSION:-7.1.1}
FFMPEG_URL=${FFMPEG_URL:-https://ffmpeg.org/releases/ffmpeg-${FFMPEG_VERSION}.tar.xz}
LIBARCHIVE_VERSION=${LIBARCHIVE_VERSION:-3.8.5}
LIBARCHIVE_URL=${LIBARCHIVE_URL:-https://github.com/libarchive/libarchive/releases/download/v${LIBARCHIVE_VERSION}/libarchive-${LIBARCHIVE_VERSION}.tar.xz}
BUILD_IMAGE=${BUILD_IMAGE:-ubuntu:22.04}
CACHE_DIR=${CACHE_DIR:-$ROOT_DIR/build/deb-cache}
OUTPUT=""

log() { printf '[portable-deb] %s\n' "$*" >&2; }
die() { printf '[portable-deb] FOUT: %s\n' "$*" >&2; exit 1; }

usage() {
    cat <<EOF
Gebruik: $(basename "$0") [opties]

Opties:
  --output BESTAND   Pad van het .deb-pakket (standaard: dist/DaisyLinux-<versie>-amd64.deb)
  -h, --help         Toon deze hulp

Omgevingsvariabelen:
  CACHE_DIR          Cache- en bouwmap (standaard: $ROOT_DIR/build/deb-cache)
  QT_DIR             Bestaande Qt 6.8.3-installatie (x86_64); anders gedownload met aqtinstall
  AQT                Pad naar een bestaande aqt-installatie (anders in een venv geïnstalleerd)
  BUILD_IMAGE        Docker-image voor de bouw (standaard: ubuntu:22.04)
  JOBS               Aantal parallelle bouwtaken in de container
  SKIP_TESTS         Zet op 1 om ctest in de container over te slaan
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
        --output)
            (($# >= 2)) || die "--output vereist een bestandspad"
            OUTPUT=$2
            shift
            ;;
        --output=*) OUTPUT=${1#*=} ;;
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

[[ "$(uname -m)" == "x86_64" ]] || die "Deze route bouwt uitsluitend x86_64/amd64-pakketten."
for tool in docker curl tar xz python3 dpkg-deb; do
    command -v "$tool" >/dev/null 2>&1 || die "Benodigd hulpmiddel ontbreekt: $tool"
done
docker info >/dev/null 2>&1 || die "Docker-demon is niet bereikbaar."

if [[ -z "$OUTPUT" ]]; then
    VERSION_TMP=$(sed -n 's/^project(DaisyLinux VERSION \([^ )]*\).*/\1/p' "$ROOT_DIR/CMakeLists.txt" | head -n 1)
    OUTPUT="$ROOT_DIR/dist/DaisyLinux-${VERSION_TMP}-amd64.deb"
else
    OUTPUT=$(abs_path "$OUTPUT")
fi
mkdir -p "$CACHE_DIR/downloads" "$CACHE_DIR/src" "$CACHE_DIR/work" "$(dirname -- "$OUTPUT")"

# ---------------------------------------------------------------------------
# 1. Qt 6.8.3 ophalen (of bestaande QT_DIR gebruiken)
# ---------------------------------------------------------------------------
if [[ -z "${QT_DIR:-}" ]]; then
    QT_DIR="$CACHE_DIR/qt/6.8.3/gcc_64"
    if [[ ! -d "$QT_DIR/lib/cmake/Qt6" || ! -f "$QT_DIR/lib/libQt6WebEngineWidgets.so.6" ]]; then
        log "Qt $QT_VERSION downloaden met aqtinstall (eenmalig, circa 1 GB)"
        AQT_BIN=${AQT:-}
        if [[ -z "$AQT_BIN" ]]; then
            VENV="$CACHE_DIR/venv"
            if [[ ! -x "$VENV/bin/aqt" ]]; then
                python3 -m venv "$VENV" || die "Kon geen Python-venv maken; installeer python3-venv of zet AQT."
                "$VENV/bin/pip" install --quiet --upgrade pip >&2
                "$VENV/bin/pip" install --quiet aqtinstall >&2 || die "Kon aqtinstall niet installeren."
            fi
            AQT_BIN="$VENV/bin/aqt"
        fi
        "$AQT_BIN" install-qt linux desktop "$QT_VERSION" linux_gcc_64 \
            -m qtmultimedia qtwebengine qtwebchannel qtpositioning qtimageformats \
            -O "$CACHE_DIR/qt" > "$CACHE_DIR/aqt-install.log" 2>&1 ||
            { tail -30 "$CACHE_DIR/aqt-install.log" >&2; die "Qt downloaden mislukt."; }
    fi
fi
QT_DIR=$(abs_path "$QT_DIR")
[[ -d "$QT_DIR/lib/cmake/Qt6" && -f "$QT_DIR/lib/libQt6WebEngineWidgets.so.6" ]] ||
    die "Qt 6.8.3 niet gevonden in $QT_DIR."

# ---------------------------------------------------------------------------
# 2. FFmpeg- en libarchive-bron ophalen en uitpakken
# ---------------------------------------------------------------------------
fetch_and_extract() {
    local url=$1
    local tarball=$2
    local dest=$3
    local marker=$4
    if [[ ! -f "$dest/$marker" ]]; then
        log "Downloaden: $url"
        curl -fL --retry 3 --retry-delay 2 -o "$tarball.part" "$url" >&2 ||
            die "Downloaden mislukt: $url"
        mv "$tarball.part" "$tarball"
        rm -rf "$dest"
        mkdir -p "$dest"
        tar -xJf "$tarball" -C "$dest" --strip-components=1 ||
            die "Uitpakken mislukt: $tarball"
    fi
}

FFMPEG_TARBALL="$CACHE_DIR/downloads/ffmpeg-${FFMPEG_VERSION}.tar.xz"
LIBARCHIVE_TARBALL="$CACHE_DIR/downloads/libarchive-${LIBARCHIVE_VERSION}.tar.xz"
fetch_and_extract "$FFMPEG_URL" "$FFMPEG_TARBALL" "$CACHE_DIR/src/ffmpeg-${FFMPEG_VERSION}" "configure"
fetch_and_extract "$LIBARCHIVE_URL" "$LIBARCHIVE_TARBALL" "$CACHE_DIR/src/libarchive-${LIBARCHIVE_VERSION}" "configure"
FFMPEG_SRC="$CACHE_DIR/src/ffmpeg-${FFMPEG_VERSION}"
LIBARCHIVE_SRC="$CACHE_DIR/src/libarchive-${LIBARCHIVE_VERSION}"

# ---------------------------------------------------------------------------
# 3. Bouwen en verpakken in een schone Ubuntu 22.04-container
# ---------------------------------------------------------------------------
WORK_DIR="$CACHE_DIR/work"
CONTAINER_NAME="daisy-portable-builder-$$"
log "Bouwcontainer starten ($BUILD_IMAGE)"
log "Qt: $QT_DIR"

# Pakketlijst zonder commentaarregels en lege regels.
PACKAGES=$(sed -e 's/#.*//' -e '/^[[:space:]]*$/d' "$SCRIPT_DIR/container-packages.txt" | tr '\n' ' ')

cleanup() {
    docker rm -f "$CONTAINER_NAME" >/dev/null 2>&1 || true
}
trap cleanup EXIT

docker run --rm --name "$CONTAINER_NAME" --platform linux/amd64 \
    -v "$ROOT_DIR:/src:ro" \
    -v "$QT_DIR:/opt/qt:ro" \
    -v "$FFMPEG_SRC:/opt/ffmpeg-src:ro" \
    -v "$LIBARCHIVE_SRC:/opt/libarchive-src:ro" \
    -v "$WORK_DIR:/work" \
    -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" \
    -e JOBS="${JOBS:-}" -e SKIP_TESTS="${SKIP_TESTS:-0}" \
    "$BUILD_IMAGE" bash -lc '
        set -Eeuo pipefail
        export DEBIAN_FRONTEND=noninteractive
        echo "[container] bouwafhankelijkheden installeren" >&2
        apt-get update -qq > /work/apt-update.log 2>&1 ||
            { tail -30 /work/apt-update.log >&2; exit 1; }
        # shellcheck disable=SC2086
        apt-get install -y -qq --no-install-recommends '"$PACKAGES"' > /work/apt-install.log 2>&1 ||
            { tail -40 /work/apt-install.log >&2; exit 1; }
        exec /src/packaging/deb/build-runtime.sh
    '

# ---------------------------------------------------------------------------
# 4. .deb bouwen van de draagbare runtime
# ---------------------------------------------------------------------------
log "Debian-pakket bouwen van $WORK_DIR/runtime"
trap - EXIT
"$SCRIPT_DIR/build-deb.sh" --runtime "$WORK_DIR/runtime" --output "$OUTPUT"
log "Klaar: $OUTPUT ($(du -h "$OUTPUT" | cut -f1))"
