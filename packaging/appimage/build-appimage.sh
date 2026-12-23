#!/usr/bin/env bash
# Bouwt een zelfstandige AppImage van DaisyLinux.
#
# Gebruik:
#   packaging/appimage/build-appimage.sh
#   packaging/appimage/build-appimage.sh --no-build
#   packaging/appimage/build-appimage.sh --build-dir build --output dist/DaisyLinux.AppImage
#
# Benodigd: een gebouwde daisyplayer, patchelf, appimagetool en een Qt 6-installatie
# met WebEngine (qtpaths6 wordt gebruikt om de paden te vinden). Zie README.md in deze map.

set -Eeuo pipefail

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
ROOT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd)

APP_NAME="DaisyLinux"
BUILD_DIR="${BUILD_DIR:-$ROOT_DIR/build}"
RUNTIME=""
OUTPUT=""
DO_BUILD=1
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 2)}"

log() { printf '[appimage] %s\n' "$*" >&2; }
die() { printf '[appimage] FOUT: %s\n' "$*" >&2; exit 1; }

usage() {
    cat <<EOF
Gebruik: $(basename "$0") [opties]

Opties:
  --no-build          Gebruik de bestaande build in --build-dir, zonder opnieuw te bouwen
  --build-dir MAP     Bouwmap met daisyplayer (standaard: $ROOT_DIR/build)
  --runtime MAP       Gebruik een voorbereide runtime (usr/bin/daisyplayer, usr/lib,
                      usr/plugins, ...) in plaats van de host-build en Qt-installatie;
                      handig voor de draagbare runtime uit packaging/deb/
  --output BESTAND    Pad van de AppImage (standaard: dist/DaisyLinux-<versie>-<arch>.AppImage)
  -h, --help          Toon deze hulp

Omgevingsvariabelen:
  APPIMAGETOOL        Pad naar appimagetool (of AppImage daarvan)
  PATCHELF            Pad naar patchelf
  QTPATHS             Pad naar qtpaths6 (standaard: qtpaths6 uit PATH)
  QT_PLUGINS          Overschrijf de Qt-pluginmap
  QT_LIBEXECS         Overschrijf de map met QtWebEngineProcess
  QT_RESOURCES        Overschrijf de map met qtwebengine_resources*.pak
  QT_TRANSLATIONS     Overschrijf de Qt-vertaalmap (met qtwebengine_locales)
  VERSION             Overschrijf de versie uit CMakeLists.txt
  ARCH                Overschrijf de architectuur (standaard: uname -m)
  JOBS                Aantal parallelle bouwtaaks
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
        --no-build) DO_BUILD=0 ;;
        --build-dir)
            (($# >= 2)) || die "--build-dir vereist een map"
            BUILD_DIR=$2
            shift
            ;;
        --build-dir=*) BUILD_DIR=${1#*=} ;;
        --runtime)
            (($# >= 2)) || die "--runtime vereist een map"
            RUNTIME=$2
            shift
            ;;
        --runtime=*) RUNTIME=${1#*=} ;;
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

BUILD_DIR=$(abs_path "$BUILD_DIR")

find_tool() {
    local configured=$1
    local name=$2
    shift 2
    if [[ -n "$configured" ]]; then
        if [[ -x "$configured" ]]; then
            printf '%s\n' "$configured"
            return 0
        fi
        if command -v "$configured" >/dev/null 2>&1; then
            command -v "$configured"
            return 0
        fi
        return 1
    fi
    if command -v "$name" >/dev/null 2>&1; then
        command -v "$name"
        return 0
    fi
    local candidate
    for candidate in "$@"; do
        if [[ -x "$candidate" ]]; then
            printf '%s\n' "$candidate"
            return 0
        fi
    done
    return 1
}

APPIMAGETOOL=$(find_tool "${APPIMAGETOOL:-}" appimagetool) ||
    die "appimagetool niet gevonden. Installeer appimagetool of zet APPIMAGETOOL=/pad/naar/appimagetool."
if [[ -z "$RUNTIME" ]]; then
    PATCHELF=$(find_tool "${PATCHELF:-}" patchelf) ||
        die "patchelf niet gevonden. Installeer patchelf of zet PATCHELF=/pad/naar/patchelf."
fi

# ---------------------------------------------------------------------------
# 0. Voorbereide runtime verpakken (draagbare Debian/Ubuntu-runtime)
# ---------------------------------------------------------------------------
if [[ -n "$RUNTIME" ]]; then
    RUNTIME=$(abs_path "$RUNTIME")
    [[ -x "$RUNTIME/usr/bin/daisyplayer" ]] ||
        die "Runtime onvolledig: $RUNTIME/usr/bin/daisyplayer ontbreekt."
    [[ -x "$RUNTIME/usr/libexec/QtWebEngineProcess" ]] ||
        die "Runtime onvolledig: $RUNTIME/usr/libexec/QtWebEngineProcess ontbreekt."
    [[ -d "$RUNTIME/usr/lib" && -d "$RUNTIME/usr/plugins/platforms" ]] ||
        die "Runtime onvolledig: usr/lib of usr/plugins/platforms ontbreekt."
    [[ -f "$RUNTIME/usr/resources/qtwebengine_resources.pak" ]] ||
        die "Runtime onvolledig: WebEngine-resources ontbreken."
    [[ -d "$RUNTIME/usr/translations/qtwebengine_locales" ]] ||
        die "Runtime onvolledig: WebEngine-locales ontbreken."

    if [[ -z "${VERSION:-}" ]]; then
        VERSION=$(sed -n 's/^project(DaisyLinux VERSION \([^ )]*\).*/\1/p' "$ROOT_DIR/CMakeLists.txt" | head -n 1)
    fi
    [[ -n "$VERSION" ]] || die "Kon de projectversie niet uit CMakeLists.txt lezen."
    ARCH="${ARCH:-$(uname -m)}"
    if [[ -z "$OUTPUT" ]]; then
        OUTPUT="$ROOT_DIR/dist/${APP_NAME}-${VERSION}-${ARCH}.AppImage"
    else
        OUTPUT=$(abs_path "$OUTPUT")
    fi
    mkdir -p "$(dirname -- "$OUTPUT")"

    APPIMAGE_WORK="$BUILD_DIR/appimage"
    APPDIR="$APPIMAGE_WORK/AppDir"
    log "AppDir uit runtime samenstellen: $APPDIR"
    rm -rf "$APPDIR"
    mkdir -p "$APPDIR/usr" "$APPDIR/usr/share/applications" \
        "$APPDIR/usr/share/icons/hicolor/256x256/apps" \
        "$APPDIR/usr/share/icons/hicolor/scalable/apps"
    cp -a "$RUNTIME/usr/." "$APPDIR/usr/"

    install -m 0755 "$SCRIPT_DIR/AppRun" "$APPDIR/AppRun"
    install -m 0644 "$ROOT_DIR/packaging/daisyplayer.desktop" "$APPDIR/daisyplayer.desktop"
    install -m 0644 "$SCRIPT_DIR/daisyplayer.png" "$APPDIR/daisyplayer.png"
    install -m 0644 "$SCRIPT_DIR/daisyplayer.png" "$APPDIR/.DirIcon"
    install -m 0644 "$ROOT_DIR/packaging/daisyplayer.desktop" "$APPDIR/usr/share/applications/daisyplayer.desktop"
    install -m 0644 "$SCRIPT_DIR/daisyplayer.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/daisyplayer.png"
    install -m 0644 "$ROOT_DIR/packaging/icons/daisyplayer.svg" "$APPDIR/usr/share/icons/hicolor/scalable/apps/daisyplayer.svg"

    log "AppImage bouwen: $OUTPUT"
    rm -f "$OUTPUT"
    ARCH="$ARCH" VERSION="$VERSION" "$APPIMAGETOOL" --no-appstream "$APPDIR" "$OUTPUT" >&2
    chmod 0755 "$OUTPUT"
    log "Klaar: $OUTPUT ($(du -h "$OUTPUT" | cut -f1))"
    printf '%s\n' "$OUTPUT"
    exit 0
fi

# ---------------------------------------------------------------------------
# 1. Bouwen (of bestaande build gebruiken)
# ---------------------------------------------------------------------------
if ((DO_BUILD)); then
    if [[ -f "$BUILD_DIR/CMakeCache.txt" ]]; then
        log "Bestaande build bijwerken: $BUILD_DIR"
        cmake --build "$BUILD_DIR" --target daisyplayer --parallel "$JOBS"
    else
        generator=()
        if command -v ninja >/dev/null 2>&1; then
            generator=(-G Ninja)
        fi
        log "Nieuwe Release-build configureren in $BUILD_DIR"
        cmake -S "$ROOT_DIR" -B "$BUILD_DIR" "${generator[@]}" \
            -DCMAKE_BUILD_TYPE=Release -DDAISY_BUILD_TESTS=OFF -DDAISY_BUILD_GUI=ON
        cmake --build "$BUILD_DIR" --target daisyplayer --parallel "$JOBS"
    fi
fi

BINARY="$BUILD_DIR/daisyplayer"
[[ -x "$BINARY" ]] || die "Uitvoerbaar bestand niet gevonden: $BINARY (bouw eerst of laat --no-build weg)."

# ---------------------------------------------------------------------------
# 2. Versie, architectuur en Qt-paden bepalen
# ---------------------------------------------------------------------------
if [[ -z "${VERSION:-}" ]]; then
    VERSION=$(sed -n 's/^project(DaisyLinux VERSION \([^ )]*\).*/\1/p' "$ROOT_DIR/CMakeLists.txt" | head -n 1)
fi
[[ -n "$VERSION" ]] || die "Kon de projectversie niet uit CMakeLists.txt lezen."
ARCH="${ARCH:-$(uname -m)}"
[[ "$ARCH" != unknown ]] || die "Kon de architectuur niet bepalen."

if [[ -z "${QT_PLUGINS:-}" || -z "${QT_LIBEXECS:-}" || -z "${QT_RESOURCES:-}" || -z "${QT_TRANSLATIONS:-}" ]]; then
    QTPATHS=$(find_tool "${QTPATHS:-}" qtpaths6 \
        /usr/lib/qt6/bin/qtpaths6 /usr/lib/x86_64-linux-gnu/qt6/bin/qtpaths6 /usr/lib64/qt6/bin/qtpaths6) ||
        die "qtpaths6 niet gevonden. Installeer Qt 6-hulpmiddelen of zet QTPATHS, QT_PLUGINS, QT_LIBEXECS, QT_RESOURCES en QT_TRANSLATIONS."
    QT_PLUGINS="${QT_PLUGINS:-$("$QTPATHS" --query QT_INSTALL_PLUGINS)}"
    QT_LIBEXECS="${QT_LIBEXECS:-$("$QTPATHS" --query QT_INSTALL_LIBEXECS)}"
    QT_DATA=$("$QTPATHS" --query QT_INSTALL_DATA)
    QT_RESOURCES="${QT_RESOURCES:-$QT_DATA/resources}"
    QT_TRANSLATIONS="${QT_TRANSLATIONS:-$("$QTPATHS" --query QT_INSTALL_TRANSLATIONS)}"
fi

[[ -d "$QT_PLUGINS" ]] || die "Qt-pluginmap niet gevonden: $QT_PLUGINS"
[[ -x "$QT_LIBEXECS/QtWebEngineProcess" ]] || die "QtWebEngineProcess niet gevonden in: $QT_LIBEXECS"
[[ -f "$QT_RESOURCES/qtwebengine_resources.pak" ]] || die "WebEngine-resources niet gevonden in: $QT_RESOURCES"
[[ -d "$QT_TRANSLATIONS/qtwebengine_locales" ]] || die "WebEngine-locales niet gevonden in: $QT_TRANSLATIONS/qtwebengine_locales"

if [[ -z "$OUTPUT" ]]; then
    OUTPUT="$ROOT_DIR/dist/${APP_NAME}-${VERSION}-${ARCH}.AppImage"
else
    OUTPUT=$(abs_path "$OUTPUT")
fi
mkdir -p "$(dirname -- "$OUTPUT")"

# ---------------------------------------------------------------------------
# 3. AppDir samenstellen
# ---------------------------------------------------------------------------
APPIMAGE_WORK="$BUILD_DIR/appimage"
APPDIR="$APPIMAGE_WORK/AppDir"
APP_LIB="$APPDIR/usr/lib"
log "AppDir voorbereiden: $APPDIR"
rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/bin" "$APP_LIB" "$APPDIR/usr/libexec" \
    "$APPDIR/usr/plugins" "$APPDIR/usr/resources" \
    "$APPDIR/usr/translations/qtwebengine_locales" \
    "$APPDIR/usr/share/applications" \
    "$APPDIR/usr/share/icons/hicolor/256x256/apps" \
    "$APPDIR/usr/share/icons/hicolor/scalable/apps"

install -m 0755 "$SCRIPT_DIR/AppRun" "$APPDIR/AppRun"
install -m 0644 "$ROOT_DIR/packaging/daisyplayer.desktop" "$APPDIR/daisyplayer.desktop"
install -m 0644 "$SCRIPT_DIR/daisyplayer.png" "$APPDIR/daisyplayer.png"
install -m 0644 "$SCRIPT_DIR/daisyplayer.png" "$APPDIR/.DirIcon"
install -m 0644 "$ROOT_DIR/packaging/daisyplayer.desktop" "$APPDIR/usr/share/applications/daisyplayer.desktop"
install -m 0644 "$SCRIPT_DIR/daisyplayer.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/daisyplayer.png"
install -m 0644 "$ROOT_DIR/packaging/icons/daisyplayer.svg" "$APPDIR/usr/share/icons/hicolor/scalable/apps/daisyplayer.svg"

install -m 0755 "$BINARY" "$APPDIR/usr/bin/daisyplayer"
install -m 0755 "$QT_LIBEXECS/QtWebEngineProcess" "$APPDIR/usr/libexec/QtWebEngineProcess"

queue=("$APPDIR/usr/bin/daisyplayer" "$APPDIR/usr/libexec/QtWebEngineProcess")

copy_plugin() {
    local rel=$1
    local src="$QT_PLUGINS/$rel"
    local dest="$APPDIR/usr/plugins/$rel"
    [[ -f "$src" ]] || die "Vereist Qt-plugin ontbreekt: $src"
    install -Dm0755 "$src" "$dest"
    queue+=("$dest")
}

copy_optional_plugin() {
    local rel=$1
    local src="$QT_PLUGINS/$rel"
    if [[ -f "$src" ]]; then
        local dest="$APPDIR/usr/plugins/$rel"
        install -Dm0755 "$src" "$dest"
        queue+=("$dest")
    fi
}

copy_plugin_group_glob() {
    local group=$1
    local found=0
    local src dest rel
    shopt -s nullglob
    local matches=("$QT_PLUGINS/$group"/*.so)
    shopt -u nullglob
    for src in "${matches[@]}"; do
        found=1
        rel="$group/$(basename -- "$src")"
        dest="$APPDIR/usr/plugins/$rel"
        install -Dm0755 "$src" "$dest"
        queue+=("$dest")
    done
    ((found)) || die "Geen plugins gevonden in: $QT_PLUGINS/$group"
}

# Platformplugins: X11, Wayland en offscreen (voor headless tests).
copy_plugin "platforms/libqxcb.so"
copy_plugin "platforms/libqwayland.so"
copy_plugin "platforms/libqoffscreen.so"
copy_plugin "platforms/libqminimal.so"
copy_plugin_group_glob "xcbglintegrations"
copy_plugin_group_glob "wayland-shell-integration"
copy_plugin_group_glob "wayland-decoration-client"
copy_plugin_group_glob "wayland-graphics-integration-client"

# Invoer en thema's.
copy_plugin "platforminputcontexts/libcomposeplatforminputcontextplugin.so"
copy_optional_plugin "platforminputcontexts/libibusplatforminputcontextplugin.so"
copy_plugin "iconengines/libqsvgicon.so"

# Afbeeldingen (PNG/JPEG/WebP/SVG en gangbare extra formaten voor omslagen).
copy_plugin "imageformats/libqjpeg.so"
copy_plugin "imageformats/libqwebp.so"
copy_plugin "imageformats/libqgif.so"
copy_plugin "imageformats/libqico.so"
copy_plugin "imageformats/libqsvg.so"
for optional_image_plugin in libqicns.so libqmng.so libqtga.so libqtiff.so libqwbmp.so; do
    copy_optional_plugin "imageformats/$optional_image_plugin"
done

# Catalogus, audio en netwerk.
copy_plugin "sqldrivers/libqsqlite.so"
copy_plugin "multimedia/libffmpegmediaplugin.so"
copy_plugin "tls/libqopensslbackend.so"
copy_optional_plugin "tls/libqcertonlybackend.so"
copy_optional_plugin "networkinformation/libqglib.so"
copy_optional_plugin "networkinformation/libqnetworkmanager.so"

# WebEngine-gegevens.
for resource in qtwebengine_resources.pak qtwebengine_resources_100p.pak \
    qtwebengine_resources_200p.pak v8_context_snapshot.bin; do
    [[ -f "$QT_RESOURCES/$resource" ]] || die "WebEngine-resource ontbreekt: $QT_RESOURCES/$resource"
    install -m 0644 "$QT_RESOURCES/$resource" "$APPDIR/usr/resources/$resource"
done
if [[ -f "$QT_RESOURCES/icudtl.dat" ]]; then
    install -m 0644 "$QT_RESOURCES/icudtl.dat" "$APPDIR/usr/resources/icudtl.dat"
fi
cp -a "$QT_TRANSLATIONS/qtwebengine_locales/." "$APPDIR/usr/translations/qtwebengine_locales/"

# ---------------------------------------------------------------------------
# 4. Alle gedeelde bibliotheken verzamelen (behalve de standaard Excludelist)
# ---------------------------------------------------------------------------
declare -A EXCLUDED=()
while IFS= read -r line || [[ -n "$line" ]]; do
    line=${line%%#*}
    line=${line//[[:space:]]/}
    [[ -n "$line" ]] && EXCLUDED["$line"]=1
done < "$SCRIPT_DIR/excludelist"

NSS_DIR=""
queue_index=0

collect_dependencies() {
    local elf ldd_output line soname resolved
    while ((queue_index < ${#queue[@]})); do
        elf=${queue[$queue_index]}
        queue_index=$((queue_index + 1))

        if ! ldd_output=$(LC_ALL=C ldd "$elf" 2>&1); then
            die "ldd mislukte voor $elf: $ldd_output"
        fi
        while IFS= read -r line; do
            case "$line" in
                *"=> not found"*)
                    die "Ontbrekende bibliotheek voor $(basename "$elf"): ${line%% =>*}"
                    ;;
                *"=> "*)
                    soname=${line%% =>*}
                    soname=${soname//[[:space:]]/}
                    resolved=${line#* => }
                    resolved=${resolved% (*}
                    ;;
                *)
                    # Regels zonder '=>' zijn de dynamic linker en linux-vdso.
                    continue
                    ;;
            esac

            if [[ "$soname" == "libnss3.so" && -z "$NSS_DIR" ]]; then
                NSS_DIR=$(dirname -- "$resolved")
            fi
            if [[ -n "${EXCLUDED[$soname]:-}" || "$soname" == ld-linux* || "$soname" == linux-vdso* ]]; then
                continue
            fi
            if [[ -e "$APP_LIB/$soname" ]]; then
                continue
            fi
            [[ -e "$resolved" ]] || die "Bibliotheek niet gevonden: $soname ($resolved)"
            # Volg symlinks en bewaar het bestand onder zijn soname.
            install -m 0755 "$resolved" "$APP_LIB/$soname"
            queue+=("$APP_LIB/$soname")
        done <<< "$ldd_output"
    done
}

collect_dependencies

# NSS laadt deze modules dynamisch (certificaatdatabase en ingebouwde CA's).
# De indeling verschilt per distributie: oudere Ubuntu-releases zetten ze in
# een nss/-submap, nieuwere zetten ze direct naast libnss3.so.
if [[ -n "$NSS_DIR" ]]; then
    NSS_MODULE_DIR=""
    for candidate in "$NSS_DIR/nss" "$NSS_DIR"; do
        if [[ -f "$candidate/libsoftokn3.so" ]]; then
            NSS_MODULE_DIR=$candidate
            break
        fi
    done
    if [[ -z "$NSS_MODULE_DIR" ]] && command -v ldconfig >/dev/null 2>&1; then
        resolved=$(ldconfig -p 2>/dev/null | awk '$1 == "libsoftokn3.so" {print $NF; exit}')
        if [[ -n "$resolved" && -f "$resolved" ]]; then
            NSS_MODULE_DIR=$(dirname -- "$resolved")
        fi
    fi
    [[ -n "$NSS_MODULE_DIR" ]] ||
        die "NSS-modules niet gevonden in $NSS_DIR/nss of $NSS_DIR (libsoftokn3.so ontbreekt)."
    for nss_file in libnssckbi.so libsoftokn3.so libsoftokn3.chk libfreebl3.so libfreebl3.chk \
        libfreeblpriv3.so libfreeblpriv3.chk libnssdbm3.so libnssdbm3.chk libssl3.so; do
        if [[ -f "$NSS_MODULE_DIR/$nss_file" && ! -e "$APP_LIB/$nss_file" ]]; then
            if [[ "$nss_file" == *.so ]]; then
                install -m 0755 "$NSS_MODULE_DIR/$nss_file" "$APP_LIB/$nss_file"
                queue+=("$APP_LIB/$nss_file")
            else
                install -m 0644 "$NSS_MODULE_DIR/$nss_file" "$APP_LIB/$nss_file"
            fi
        fi
    done
    for nss_required in libsoftokn3.so libnssckbi.so; do
        [[ -f "$APP_LIB/$nss_required" ]] ||
            die "Vereiste NSS-module ontbreekt in de AppDir: $nss_required"
    done
    collect_dependencies
fi

# ---------------------------------------------------------------------------
# 5. RPATH's zetten zodat alles relatief vanuit de AppDir wordt geladen
# ---------------------------------------------------------------------------
log "RPATH's bijwerken"
while IFS= read -r -d '' lib; do
    "$PATCHELF" --set-rpath '$ORIGIN' "$lib"
done < <(find "$APP_LIB" -maxdepth 1 -type f -name '*.so*' -print0)

for executable in "$APPDIR/usr/bin/daisyplayer" "$APPDIR/usr/libexec/QtWebEngineProcess"; do
    "$PATCHELF" --set-rpath '$ORIGIN/../lib' "$executable"
done

while IFS= read -r -d '' plugin; do
    "$PATCHELF" --set-rpath '$ORIGIN/../../lib' "$plugin"
done < <(find "$APPDIR/usr/plugins" -type f -name '*.so' -print0)

# Controleer dat elk bestand in de AppDir alle afhankelijkheden kan vinden.
log "Afhankelijkheden in de AppDir controleren"
check_failed=0
while IFS= read -r -d '' elf; do
    missing=$(LC_ALL=C LD_LIBRARY_PATH="$APP_LIB" ldd "$elf" 2>&1 | grep 'not found' || true)
    if [[ -n "$missing" ]]; then
        printf '%s\n' "$missing" | sed "s|^|[appimage] ontbreekt voor $(basename "$elf"): |" >&2
        check_failed=1
    fi
done < <(find "$APPDIR/usr/bin" "$APPDIR/usr/libexec" "$APPDIR/usr/plugins" "$APP_LIB" \
    -type f \( -name 'daisyplayer' -o -name 'QtWebEngineProcess' -o -name '*.so*' \) -print0)
((check_failed == 0)) || die "De AppDir bevat niet-resolveerbare bibliotheekafhankelijkheden."

# ---------------------------------------------------------------------------
# 6. AppImage verpakken
# ---------------------------------------------------------------------------
log "AppImage bouwen: $OUTPUT"
rm -f "$OUTPUT"
ARCH="$ARCH" VERSION="$VERSION" "$APPIMAGETOOL" --no-appstream "$APPDIR" "$OUTPUT" >&2
chmod 0755 "$OUTPUT"

log "Klaar: $OUTPUT ($(du -h "$OUTPUT" | cut -f1))"
printf '%s\n' "$OUTPUT"
