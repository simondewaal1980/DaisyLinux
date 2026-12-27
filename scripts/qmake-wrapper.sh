#!/bin/bash
# qmake-wrapper: gebruikt de systeem-Qt als die aanwezig is, anders een lokaal
# uitgepakte Qt 6-ontwikkelomgeving in ~/.local/daisylinux-root of $DAISY_QT_ROOT.
set -e
# cxx-qt's Qt detection runs qmake with a cleared environment; recover the essentials.
if [ -z "${PATH:-}" ]; then
  export PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"
fi
if [ -z "${HOME:-}" ]; then
  HOME="$(getent passwd "$(id -u)" 2>/dev/null | cut -d: -f6 || true)"
  [ -n "$HOME" ] && export HOME
fi
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="${DAISY_QT_ROOT:-}"
if [ -z "$ROOT" ] && [ -n "${HOME:-}" ] && [ -f "$HOME/.local/daisylinux-root/usr/include/x86_64-linux-gnu/qt6/QtCore/qglobal.h" ]; then
  ROOT="$HOME/.local/daisylinux-root"
fi
QMAKE="$ROOT/usr/lib/qt6/bin/qmake"
if [ -n "$ROOT" ] && [ -x "$QMAKE" ] && [ -f "$ROOT/usr/include/x86_64-linux-gnu/qt6/QtCore/qglobal.h" ]; then
  export LD_LIBRARY_PATH="$ROOT/usr/lib/x86_64-linux-gnu:$ROOT/usr/lib/x86_64-linux-gnu/qt6/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
  export QML_IMPORT_PATH="$ROOT/usr/lib/x86_64-linux-gnu/qt6/qml${QML_IMPORT_PATH:+:$QML_IMPORT_PATH}"
  CONF="$(mktemp "${TMPDIR:-/tmp}/daisylinux-qt-XXXXXX.conf")"
  trap 'rm -f "$CONF"' EXIT
  sed "s#@QT_ROOT@#$ROOT#g" "$SCRIPT_DIR/qt.conf" > "$CONF"
  "$QMAKE" -qtconf "$CONF" "$@"
  exit $?
fi
if [ -x /usr/bin/qmake6 ]; then
  exec /usr/bin/qmake6 "$@"
fi
if [ -x /usr/lib/qt6/bin/qmake6 ]; then
  exec /usr/lib/qt6/bin/qmake6 "$@"
fi
echo "qmake6 niet gevonden. Installeer Qt 6-ontwikkelpakketten (zie README.md)." >&2
exit 1
