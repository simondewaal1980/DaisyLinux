#!/usr/bin/env bash
# Bouwt de Rust-applicatie in de bouwcontainer en stelt daarna de verplaatsbare
# runtime samen. Dit script wordt aangeroepen door build-portable-deb.sh in een
# Ubuntu 22.04-container met de benodigde pakketten uit container-packages.txt.
#
# Omgevingsvariabelen:
#   SOURCE_DIR        DaisyLinux-bronmap (standaard: /src, alleen-lezen)
#   QT_DIR            Officiële Qt 6.10.2-installatie (standaard: /opt/qt)
#   WORK_DIR          Schrijfbare bouwmap (standaard: /work)
#   JOBS              Parallelle bouwtaken (standaard: nproc)
#   SKIP_TESTS        Zet op 1 om cargo test over te slaan
#   HOST_UID/HOST_GID Eigenaar van WORK_DIR na afloop (voor bind-mounts)

set -Eeuo pipefail

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
SOURCE_DIR=${SOURCE_DIR:-/src}
QT_DIR=${QT_DIR:-/opt/qt}
WORK_DIR=${WORK_DIR:-/work}
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 2)}
SKIP_TESTS=${SKIP_TESTS:-0}

APP_BUILD_DIR="$WORK_DIR/build"
RUNTIME="$WORK_DIR/runtime"

log() { printf '[runtime-build] %s\n' "$*" >&2; }
die() { printf '[runtime-build] FOUT: %s\n' "$*" >&2; exit 1; }

[[ -f "$SOURCE_DIR/Cargo.toml" ]] || die "Bronmap onvolledig: $SOURCE_DIR/Cargo.toml ontbreekt."
[[ -d "$QT_DIR/lib/cmake/Qt6" ]] || die "Qt 6 niet gevonden in $QT_DIR."
if [[ -n "${RUST_HOME:-}" && -x "$RUST_HOME/bin/cargo" ]]; then
    export PATH="$RUST_HOME/bin:$PATH"
fi
command -v cargo >/dev/null 2>&1 || die "cargo niet gevonden in PATH."
command -v ffmpeg >/dev/null 2>&1 || die "ffmpeg niet gevonden in PATH."
export CARGO_HOME="${CARGO_HOME:-$WORK_DIR/cargo-home}"
export CARGO_BUILD_JOBS="${JOBS:-$(nproc 2>/dev/null || echo 2)}"
mkdir -p "$WORK_DIR" "$CARGO_HOME"

# ---------------------------------------------------------------------------
# 3. DaisyLinux bouwen en testen
# ---------------------------------------------------------------------------
log "DaisyLinux bouwen met Cargo in $APP_BUILD_DIR"
mkdir -p "$APP_BUILD_DIR"
export QMAKE="$QT_DIR/bin/qmake"
export PATH="$QT_DIR/bin:$PATH"
export LD_LIBRARY_PATH="$QT_DIR/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
(cd "$SOURCE_DIR" && CARGO_TARGET_DIR="$APP_BUILD_DIR" cargo build --release --locked --bin daisyplayer) \
    > "$WORK_DIR/cargo-build.log" 2>&1 ||
    { tail -80 "$WORK_DIR/cargo-build.log" >&2; die "Bouwen mislukt."; }

if [[ "$SKIP_TESTS" != 1 ]]; then
    log "Tests uitvoeren"
    (cd "$SOURCE_DIR" && CARGO_TARGET_DIR="$APP_BUILD_DIR" cargo test --workspace --locked) \
        > "$WORK_DIR/cargo-test.log" 2>&1 || { tail -80 "$WORK_DIR/cargo-test.log" >&2; die "Tests mislukt."; }
fi

# ---------------------------------------------------------------------------
# 4. Verplaatsbare runtime samenstellen
# ---------------------------------------------------------------------------
log "Runtime samenstellen in $RUNTIME"
QT_DIR="$QT_DIR" \
APP_BINARY="$APP_BUILD_DIR/release/daisyplayer" \
RUNTIME="$RUNTIME" \
    "$SCRIPT_DIR/stage-runtime.sh"

if [[ "$(id -u)" == 0 && -n "${HOST_UID:-}" && -n "${HOST_GID:-}" ]]; then
    chown -R "$HOST_UID:$HOST_GID" "$WORK_DIR"
fi
log "Klaar: $RUNTIME"
