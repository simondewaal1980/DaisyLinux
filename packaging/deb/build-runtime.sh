#!/usr/bin/env bash
# Bouwt de applicatie, FFmpeg en libarchive in de bouwcontainer en stelt daarna
# de verplaatsbare runtime samen. Dit script wordt aangeroepen door
# build-portable-deb.sh in een Ubuntu 22.04-container met de benodigde
# pakketten uit container-packages.txt.
#
# Omgevingsvariabelen:
#   SOURCE_DIR        DaisyLinux-bronmap (standaard: /src, alleen-lezen)
#   QT_DIR            Officiële Qt 6.8.3-installatie (standaard: /opt/qt)
#   WORK_DIR          Schrijfbare bouwmap (standaard: /work)
#   FFMPEG_SRC        Uitgepakte FFmpeg 7.1.1-bron (standaard: /opt/ffmpeg-src)
#   LIBARCHIVE_SRC    Uitgepakte libarchive 3.8.5-bron (standaard: /opt/libarchive-src)
#   JOBS              Parallelle bouwtaken (standaard: nproc)
#   SKIP_TESTS        Zet op 1 om ctest over te slaan
#   HOST_UID/HOST_GID Eigenaar van WORK_DIR na afloop (voor bind-mounts)

set -Eeuo pipefail

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
SOURCE_DIR=${SOURCE_DIR:-/src}
QT_DIR=${QT_DIR:-/opt/qt}
WORK_DIR=${WORK_DIR:-/work}
FFMPEG_SRC=${FFMPEG_SRC:-/opt/ffmpeg-src}
LIBARCHIVE_SRC=${LIBARCHIVE_SRC:-/opt/libarchive-src}
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 2)}
SKIP_TESTS=${SKIP_TESTS:-0}

FFMPEG_PREFIX="$WORK_DIR/ffmpeg-install"
LIBARCHIVE_PREFIX="$WORK_DIR/libarchive-install"
APP_BUILD_DIR="$WORK_DIR/build"
RUNTIME="$WORK_DIR/runtime"

log() { printf '[runtime-build] %s\n' "$*" >&2; }
die() { printf '[runtime-build] FOUT: %s\n' "$*" >&2; exit 1; }

[[ -f "$SOURCE_DIR/CMakeLists.txt" ]] || die "Bronmap onvolledig: $SOURCE_DIR/CMakeLists.txt ontbreekt."
[[ -d "$QT_DIR/lib/cmake/Qt6" ]] || die "Qt 6 niet gevonden in $QT_DIR."
[[ -d "$FFMPEG_SRC" ]] || die "FFmpeg-bron niet gevonden in $FFMPEG_SRC."
[[ -d "$LIBARCHIVE_SRC" ]] || die "libarchive-bron niet gevonden in $LIBARCHIVE_SRC."
mkdir -p "$WORK_DIR"

# ---------------------------------------------------------------------------
# 1. FFmpeg 7.1.1 (alleen de benodigde bibliotheken, LGPL-build)
# ---------------------------------------------------------------------------
if [[ ! -f "$FFMPEG_PREFIX/lib/libavfilter.so" ]]; then
    log "FFmpeg bouwen in $FFMPEG_PREFIX"
    rm -rf "$WORK_DIR/ffmpeg-src"
    cp -a "$FFMPEG_SRC" "$WORK_DIR/ffmpeg-src"
    (
        cd "$WORK_DIR/ffmpeg-src"
        ./configure \
            --prefix="$FFMPEG_PREFIX" \
            --enable-shared --disable-static \
            --disable-programs --disable-doc \
            --disable-avdevice --disable-postproc \
            --disable-network --disable-autodetect --disable-debug \
            > "$WORK_DIR/ffmpeg-configure.log" 2>&1
        make -j"$JOBS" > "$WORK_DIR/ffmpeg-make.log" 2>&1
        make install > "$WORK_DIR/ffmpeg-install.log" 2>&1
    ) || die "FFmpeg bouwen mislukt; zie $WORK_DIR/ffmpeg-*.log."
else
    log "Bestaande FFmpeg-build gebruiken: $FFMPEG_PREFIX"
fi

# ---------------------------------------------------------------------------
# 2. libarchive 3.8.5 (zonder libxml2/ICU; ZIP-uitpakken via libarchive)
# ---------------------------------------------------------------------------
if [[ ! -f "$LIBARCHIVE_PREFIX/lib/libarchive.so.13" ]]; then
    log "libarchive bouwen in $LIBARCHIVE_PREFIX"
    rm -rf "$WORK_DIR/libarchive-src"
    cp -a "$LIBARCHIVE_SRC" "$WORK_DIR/libarchive-src"
    (
        cd "$WORK_DIR/libarchive-src"
        ./configure \
            --prefix="$LIBARCHIVE_PREFIX" \
            --enable-shared --disable-static \
            --without-xml2 --without-expat --without-nettle --without-openssl \
            --disable-acl --disable-xattr \
            --disable-bsdtar --disable-bsdcpio --disable-bsdcat --disable-bsdunzip \
            > "$WORK_DIR/libarchive-configure.log" 2>&1
        make -j"$JOBS" > "$WORK_DIR/libarchive-make.log" 2>&1
        make install > "$WORK_DIR/libarchive-install.log" 2>&1
    ) || die "libarchive bouwen mislukt; zie $WORK_DIR/libarchive-*.log."
else
    log "Bestaande libarchive-build gebruiken: $LIBARCHIVE_PREFIX"
fi

# ---------------------------------------------------------------------------
# 3. DaisyLinux bouwen en testen
# ---------------------------------------------------------------------------
log "DaisyLinux bouwen in $APP_BUILD_DIR"
export PKG_CONFIG_PATH="$FFMPEG_PREFIX/lib/pkgconfig:$LIBARCHIVE_PREFIX/lib/pkgconfig"
cmake -S "$SOURCE_DIR" -B "$APP_BUILD_DIR" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$QT_DIR;$FFMPEG_PREFIX;$LIBARCHIVE_PREFIX" \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DDAISY_BUILD_TESTS=ON -DDAISY_BUILD_GUI=ON \
    > "$WORK_DIR/cmake-configure.log" 2>&1 ||
    { tail -60 "$WORK_DIR/cmake-configure.log" >&2; die "CMake-configuratie mislukt."; }
cmake --build "$APP_BUILD_DIR" --parallel "$JOBS" > "$WORK_DIR/cmake-build.log" 2>&1 ||
    { grep -n -A4 -B2 -iE 'error|fout' "$WORK_DIR/cmake-build.log" | head -80 >&2; die "Bouwen mislukt."; }

if [[ "$SKIP_TESTS" != 1 ]]; then
    log "Tests uitvoeren"
    mkdir -p /tmp/opencode/xdg-runtime /tmp/opencode/home
    chmod 700 /tmp/opencode/xdg-runtime
    (
        cd "$APP_BUILD_DIR"
        LD_LIBRARY_PATH="$FFMPEG_PREFIX/lib:$LIBARCHIVE_PREFIX/lib:$QT_DIR/lib" \
            ctest --output-on-failure -j"$(( JOBS < 4 ? JOBS : 4 ))"
    ) > "$WORK_DIR/ctest.log" 2>&1 || { tail -50 "$WORK_DIR/ctest.log" >&2; die "Tests mislukt."; }
    grep -E 'tests passed|Test #' "$WORK_DIR/ctest.log" >&2 || true
fi

# ---------------------------------------------------------------------------
# 4. Verplaatsbare runtime samenstellen
# ---------------------------------------------------------------------------
log "Runtime samenstellen in $RUNTIME"
QT_DIR="$QT_DIR" \
FFMPEG_PREFIX="$FFMPEG_PREFIX" \
LIBARCHIVE_PREFIX="$LIBARCHIVE_PREFIX" \
APP_BINARY="$APP_BUILD_DIR/daisyplayer" \
RUNTIME="$RUNTIME" \
    "$SCRIPT_DIR/stage-runtime.sh"

if [[ "$(id -u)" == 0 && -n "${HOST_UID:-}" && -n "${HOST_GID:-}" ]]; then
    chown -R "$HOST_UID:$HOST_GID" "$WORK_DIR"
fi
log "Klaar: $RUNTIME"
