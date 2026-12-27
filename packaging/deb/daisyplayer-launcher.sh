#!/bin/sh
# Start DaisyLinux met de gebundelde Qt/QML-runtime. ffmpeg, ffprobe en curl
# komen uit de bundel of anders van het systeem.
#
# Dit script staat in /usr/lib/daisylinux en wordt aangeroepen via de symlink
# /usr/bin/daisyplayer. De map van de runtime wordt afgeleid van het script zelf,
# zodat dezelfde launcher ook werkt in een uitgepakt pakket of een bouwboom.
set -eu

SELF=$(readlink -f -- "$0")
DAISY_DIR=$(CDPATH= cd -- "$(dirname -- "$SELF")" && pwd)

# Gebruik altijd de meegeleverde bibliotheken; de GPU-stack en glibc komen van
# het systeem.
LD_LIBRARY_PATH="$DAISY_DIR/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export LD_LIBRARY_PATH

# Qt-plugins, -resources en WebEngine-hulpmiddelen uitsluitend uit de bundel.
QT_PLUGIN_PATH="$DAISY_DIR/plugins"
QT_QPA_PLATFORM_PLUGIN_PATH="$DAISY_DIR/plugins/platforms"
QTWEBENGINEPROCESS_PATH="$DAISY_DIR/libexec/QtWebEngineProcess"
QTWEBENGINE_RESOURCES_PATH="$DAISY_DIR/resources"
QTWEBENGINE_LOCALES_PATH="$DAISY_DIR/translations/qtwebengine_locales"
QML_IMPORT_PATH="$DAISY_DIR/qml"
QML2_IMPORT_PATH="$DAISY_DIR/qml"
export QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH
export QTWEBENGINEPROCESS_PATH QTWEBENGINE_RESOURCES_PATH QTWEBENGINE_LOCALES_PATH
export QML_IMPORT_PATH QML2_IMPORT_PATH
export PATH="$DAISY_DIR/bin:$PATH"

exec "$DAISY_DIR/bin/daisyplayer" "$@"
