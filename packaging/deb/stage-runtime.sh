#!/usr/bin/env bash
# Stelt een verplaatsbare DaisyLinux-runtime samen met dezelfde boomstructuur
# als de AppDir van de AppImage:
#
#   usr/bin/daisyplayer
#   usr/libexec/QtWebEngineProcess
#   usr/lib/*.so*
#   usr/plugins/...
#   usr/resources/...
#   usr/translations/qtwebengine_locales/...
#
# De runtime wordt gebruikt door build-runtime.sh en build-deb.sh en kan ook
# als basis voor een AppImage dienen. Draai dit script in de bouwomgeving
# waarin de applicatie, Qt, FFmpeg en libarchive zijn gebouwd.
#
# Omgevingsvariabelen:
#   QT_DIR            Qt-installatie met lib/, qml/, libexec/, plugins/,
#                     resources/ en translations/qtwebengine_locales/
#                     (standaard: /opt/qt, officieel Qt 6.10.2)
#   APP_BINARY        Gebouwde daisyplayer (standaard: /work/target/release/daisyplayer)
#   RUNTIME           Uitvoermap (standaard: /work/runtime)
#   PATCHELF/STRIP    Te gebruiken hulpmiddelen (standaard uit PATH)
set -Eeuo pipefail

QT_DIR=${QT_DIR:-/opt/qt}
APP_BINARY=${APP_BINARY:-/work/target/release/daisyplayer}
RUNTIME=${RUNTIME:-/work/runtime}
PATCHELF=${PATCHELF:-patchelf}
STRIP=${STRIP:-strip}
SYS_LIB=/usr/lib/x86_64-linux-gnu

log() { printf '[runtime] %s\n' "$*" >&2; }
die() { printf '[runtime] FOUT: %s\n' "$*" >&2; exit 1; }

[[ -x "$APP_BINARY" ]] || die "Applicatie ontbreekt: $APP_BINARY"
[[ -x "$QT_DIR/libexec/QtWebEngineProcess" ]] || die "QtWebEngineProcess ontbreekt in $QT_DIR"
[[ -d "$QT_DIR/plugins/platforms" ]] || die "Qt-plugins ontbreken in $QT_DIR"

log "Runtime voorbereiden: $RUNTIME"
rm -rf "$RUNTIME"
mkdir -p "$RUNTIME/usr/bin" "$RUNTIME/usr/lib" "$RUNTIME/usr/libexec" \
    "$RUNTIME/usr/plugins" "$RUNTIME/usr/resources" \
    "$RUNTIME/usr/translations/qtwebengine_locales" "$RUNTIME/usr/qml"

install -m 0755 "$APP_BINARY" "$RUNTIME/usr/bin/daisyplayer"
install -m 0755 "$QT_DIR/libexec/QtWebEngineProcess" "$RUNTIME/usr/libexec/QtWebEngineProcess"
if [[ -d "$QT_DIR/qml" ]]; then
    # Alleen de QML-modules die de QML-interface en QtWebEngine daadwerkelijk
    # gebruiken; zo blijven ongebruikte modules (QtQuick3D, QtMultimedia) en
    # hun extra bibliotheekafhankelijkheden buiten de bundel.
    for qml_module in QML Qt QtCore QtNetwork QtQml QtQuick QtWebChannel QtWebEngine QtPositioning; do
        if [[ -d "$QT_DIR/qml/$qml_module" ]]; then
            cp -a "$QT_DIR/qml/$qml_module" "$RUNTIME/usr/qml/"
        fi
    done
else
    log "Waarschuwing: Qt QML-modules niet gevonden in $QT_DIR/qml"
fi

copy_plugin() {
    local rel=$1
    local src="$QT_DIR/plugins/$rel"
    [[ -f "$src" ]] || die "Vereist Qt-plugin ontbreekt: $src"
    install -Dm0755 "$src" "$RUNTIME/usr/plugins/$rel"
}

copy_optional_plugin() {
    local rel=$1
    local src="$QT_DIR/plugins/$rel"
    if [[ -f "$src" ]]; then
        install -Dm0755 "$src" "$RUNTIME/usr/plugins/$rel"
    fi
}

copy_plugin_group_glob() {
    local group=$1
    local found=0
    local src
    shopt -s nullglob
    local matches=("$QT_DIR/plugins/$group"/*.so)
    shopt -u nullglob
    for src in "${matches[@]}"; do
        found=1
        install -Dm0755 "$src" "$RUNTIME/usr/plugins/$group/$(basename -- "$src")"
    done
    ((found)) || die "Geen plugins gevonden in: $QT_DIR/plugins/$group"
}

# Platformplugins: X11, Wayland (Qt 6.10 gebruikt libqwayland.so; oudere
# Qt-versies gebruikten -generic/-egl), offscreen en minimal.
copy_plugin "platforms/libqxcb.so"
if [[ -f "$QT_DIR/plugins/platforms/libqwayland.so" ]]; then
    copy_plugin "platforms/libqwayland.so"
else
    copy_plugin "platforms/libqwayland-generic.so"
    copy_plugin "platforms/libqwayland-egl.so"
fi
copy_plugin "platforms/libqoffscreen.so"
copy_plugin "platforms/libqminimal.so"
copy_plugin_group_glob "xcbglintegrations"
copy_plugin_group_glob "wayland-shell-integration"
copy_plugin_group_glob "wayland-decoration-client"
# Vulkan is optioneel en niet nodig voor de applicatie; de Vulkan-client-plugin
# zou een extra hostafhankelijkheid (libvulkan1) toevoegen.
copy_optional_plugin "wayland-graphics-integration-client/libdmabuf-server.so"
copy_optional_plugin "wayland-graphics-integration-client/libdrm-egl-server.so"
copy_optional_plugin "wayland-graphics-integration-client/libqt-plugin-wayland-egl.so"
copy_optional_plugin "wayland-graphics-integration-client/libshm-emulation-server.so"

# Invoer en thema's.
copy_plugin "platforminputcontexts/libcomposeplatforminputcontextplugin.so"
copy_optional_plugin "platforminputcontexts/libibusplatforminputcontextplugin.so"
copy_plugin "iconengines/libqsvgicon.so"

# Afbeeldingen.
copy_plugin "imageformats/libqjpeg.so"
copy_plugin "imageformats/libqwebp.so"
copy_plugin "imageformats/libqgif.so"
copy_plugin "imageformats/libqico.so"
copy_plugin "imageformats/libqsvg.so"
for optional_image_plugin in libqicns.so libqmng.so libqtga.so libqtiff.so libqwbmp.so; do
    copy_optional_plugin "imageformats/$optional_image_plugin"
done

# Catalogus en netwerk. De Rust-versie decodeert audio via de ffmpeg-CLI en
# gebruikt Qt Multimedia niet, dus de multimediaplugin blijft buiten de bundel.
copy_plugin "sqldrivers/libqsqlite.so"
copy_plugin "tls/libqopensslbackend.so"
copy_optional_plugin "tls/libqcertonlybackend.so"

# WebEngine-gegevens.
for resource in qtwebengine_resources.pak qtwebengine_resources_100p.pak \
    qtwebengine_resources_200p.pak v8_context_snapshot.bin; do
    [[ -f "$QT_DIR/resources/$resource" ]] || die "WebEngine-resource ontbreekt: $QT_DIR/resources/$resource"
    install -m 0644 "$QT_DIR/resources/$resource" "$RUNTIME/usr/resources/$resource"
done
if [[ -f "$QT_DIR/resources/icudtl.dat" ]]; then
    install -m 0644 "$QT_DIR/resources/icudtl.dat" "$RUNTIME/usr/resources/icudtl.dat"
fi
cp -a "$QT_DIR/translations/qtwebengine_locales/." "$RUNTIME/usr/translations/qtwebengine_locales/"

# ---------------------------------------------------------------------------
# Bibliotheken verzamelen
# ---------------------------------------------------------------------------
declare -A EXCLUDED=()
add_excluded() {
    local name
    for name in "$@"; do EXCLUDED["$name"]=1; done
}

# Glibc en aan glibc gebonden NSS-modules komen altijd van het systeem.
add_excluded \
    ld-linux-x86-64.so.2 ld-linux-aarch64.so.1 linux-vdso.so.1 linux-gate.so.1 \
    libc.so.6 libm.so.6 libmvec.so.1 libpthread.so.0 libdl.so.2 librt.so.1 \
    libresolv.so.2 libutil.so.1 libanl.so.1 libBrokenLocale.so.1 libthread_db.so.1 \
    libnss_compat.so.2 libnss_dns.so.2 libnss_files.so.2 libnss_hesiod.so.2 \
    libnss_nis.so.2 libnss_nisplus.so.2 libnss_systemd.so.2

# GPU-stack en kernel/display-drivers komen van het systeem (Mesa, libdrm, libgbm).
add_excluded \
    libGL.so.1 libEGL.so.1 libGLESv2.so.2 libGLESv1_CM.so.2 libGLESv1_CM.so.1 \
    libGLdispatch.so.0 libGLX.so.0 libOpenGL.so.0 libglapi.so.0 \
    libdrm.so.2 libdrm_amdgpu.so.1 libdrm_intel.so.1 libdrm_nouveau.so.2 \
    libdrm_radeon.so.1 libgbm.so.1 libvulkan.so.1

# ALSA komt van het systeem: libasound laadt dynamisch hostplugins
# (libasound_module_pcm_pipewire.so enzovoort) die bij de systeemversie horen.
add_excluded \
    libasound.so.2 libjack.so.0 libpipewire-0.3.so.0

# C/C++-runtime en Wayland-bibliotheken komen van het systeem. De host-GPU-
# stack (Mesa/EGL/GLX) is tegen de libstdc++ en libwayland van de distributie
# gebouwd; een oudere meegebundelde kopie kan het laden van EGL/GLX breken.
# Bovendien gebruikt de applicatie geen C++-symbolen die nieuwer zijn dan de
# libstdc++ van de doelplatforms.
add_excluded \
    libstdc++.so.6 libgcc_s.so.1 \
    libwayland-client.so.0 libwayland-cursor.so.0 libwayland-egl.so.1 \
    libwayland-server.so.0

NSS_DIR=""
queue=( "$RUNTIME/usr/bin/daisyplayer" "$RUNTIME/usr/libexec/QtWebEngineProcess" )
while IFS= read -r -d '' plugin; do
    queue+=( "$plugin" )
done < <(find "$RUNTIME/usr/plugins" "$RUNTIME/usr/qml" -type f -name '*.so' -print0)
queue_index=0

add_library() {
    local soname=$1
    local resolved=$2
    local dest="$RUNTIME/usr/lib/$soname"
    if [[ -e "$dest" ]]; then
        return 0
    fi
    [[ -e "$resolved" ]] || die "Bibliotheek niet gevonden: $soname ($resolved)"
    install -m 0755 "$resolved" "$dest"
    queue+=( "$dest" )
}

collect_dependencies() {
    local elf ldd_output line soname resolved
    while ((queue_index < ${#queue[@]})); do
        elf=${queue[$queue_index]}
        queue_index=$((queue_index + 1))

        local search_path="$QT_DIR/lib"
        if ! ldd_output=$(LC_ALL=C LD_LIBRARY_PATH="$search_path" ldd "$elf" 2>&1); then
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
                    continue
                    ;;
            esac

            if [[ "$soname" == "libnss3.so" && -z "$NSS_DIR" ]]; then
                NSS_DIR=$(dirname -- "$resolved")
            fi
            if [[ -n "${EXCLUDED[$soname]:-}" || "$soname" == ld-linux* || "$soname" == linux-vdso* ]]; then
                continue
            fi
            add_library "$soname" "$resolved"
        done <<< "$ldd_output"
    done
}

collect_dependencies

# NSS laadt deze modules dynamisch (certificaatdatabase en ingebouwde CA's).
# De indeling verschilt per distributie: Ubuntu 22.04/24.04 zet ze in een
# nss/-submap, nieuwere versies zetten ze direct naast libnss3.so.
if [[ -z "$NSS_DIR" ]]; then
    NSS_DIR=$(dirname -- "$(LD_LIBRARY_PATH="$QT_DIR/lib" ldd "$QT_DIR/lib/libQt6WebEngineCore.so.6" | awk '/libnss3.so =>/ {print $3; exit}')")
fi
[[ -d "$NSS_DIR" ]] || die "NSS-map niet gevonden: $NSS_DIR"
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
    if [[ -f "$NSS_MODULE_DIR/$nss_file" && ! -e "$RUNTIME/usr/lib/$nss_file" ]]; then
        if [[ "$nss_file" == *.so ]]; then
            install -m 0755 "$NSS_MODULE_DIR/$nss_file" "$RUNTIME/usr/lib/$nss_file"
            queue+=( "$RUNTIME/usr/lib/$nss_file" )
        else
            install -m 0644 "$NSS_MODULE_DIR/$nss_file" "$RUNTIME/usr/lib/$nss_file"
        fi
    fi
done
for nss_required in libsoftokn3.so libnssckbi.so; do
    [[ -f "$RUNTIME/usr/lib/$nss_required" ]] ||
        die "Vereiste NSS-module ontbreekt in de runtime: $nss_required"
done

# OpenSSL wordt door de TLS-plugin dynamisch geladen.
for openssl_lib in libssl.so.3 libcrypto.so.3; do
    if [[ -f "$SYS_LIB/$openssl_lib" && ! -e "$RUNTIME/usr/lib/$openssl_lib" ]]; then
        install -m 0755 "$SYS_LIB/$openssl_lib" "$RUNTIME/usr/lib/$openssl_lib"
        queue+=( "$RUNTIME/usr/lib/$openssl_lib" )
    fi
done

collect_dependencies

# ---------------------------------------------------------------------------
# RPATH's zetten en overbodige symbolen verwijderen
# ---------------------------------------------------------------------------
log "RPATH's bijwerken en strippen"
while IFS= read -r -d '' lib; do
    "$PATCHELF" --set-rpath '$ORIGIN' "$lib"
    "$STRIP" --strip-unneeded "$lib" 2>/dev/null || true
done < <(find "$RUNTIME/usr/lib" -maxdepth 1 -type f -name '*.so*' -print0)

for executable in "$RUNTIME/usr/bin/daisyplayer" "$RUNTIME/usr/libexec/QtWebEngineProcess"; do
    "$PATCHELF" --set-rpath '$ORIGIN/../lib' "$executable"
    "$STRIP" --strip-unneeded "$executable" 2>/dev/null || true
done

while IFS= read -r -d '' plugin; do
    "$PATCHELF" --set-rpath '$ORIGIN/../../lib' "$plugin"
    "$STRIP" --strip-unneeded "$plugin" 2>/dev/null || true
done < <(find "$RUNTIME/usr/plugins" -type f -name '*.so' -print0)

# QML-plugins staan dieper in usr/qml; de launcher zet LD_LIBRARY_PATH al op
# usr/lib, maar een relatieve RPATH maakt de runtime ook zonder launcher bruikbaar.
if [[ -d "$RUNTIME/usr/qml" ]]; then
    while IFS= read -r -d '' qml_plugin; do
        dir=$(dirname -- "${qml_plugin#"$RUNTIME/usr/qml/"}")
        up="../" # van usr/qml/ naar usr/
        while [[ "$dir" != "." && "$dir" != "/" ]]; do
            up="../$up"
            dir=$(dirname -- "$dir")
        done
        "$PATCHELF" --set-rpath "\$ORIGIN/${up}lib" "$qml_plugin"
        "$STRIP" --strip-unneeded "$qml_plugin" 2>/dev/null || true
    done < <(find "$RUNTIME/usr/qml" -type f -name '*.so' -print0)
fi

# ---------------------------------------------------------------------------
# Controle: niets mag ontbreken
# ---------------------------------------------------------------------------
log "Afhankelijkheden in de runtime controleren"
check_failed=0
while IFS= read -r -d '' elf; do
    missing=$(LC_ALL=C LD_LIBRARY_PATH="$RUNTIME/usr/lib" ldd "$elf" 2>&1 | grep 'not found' || true)
    if [[ -n "$missing" ]]; then
        printf '%s\n' "$missing" | sed "s|^|[runtime] ontbreekt voor $(basename "$elf"): |" >&2
        check_failed=1
    fi
done < <(find "$RUNTIME/usr/bin" "$RUNTIME/usr/libexec" "$RUNTIME/usr/plugins" \
    "$RUNTIME/usr/qml" "$RUNTIME/usr/lib" \
    -type f \( -name 'daisyplayer' -o -name 'QtWebEngineProcess' -o -name '*.so*' \) -print0)
((check_failed == 0)) || die "De runtime bevat niet-resolveerbare bibliotheekafhankelijkheden."

log "Runtime klaar: $RUNTIME ($(du -sh "$RUNTIME" | cut -f1))"
