pragma Singleton
import QtQuick

QtObject {
    id: theme
    property string mode: "system"
    property bool systemDark: Qt.styleHints.colorScheme === Qt.ColorScheme.Dark
    readonly property bool dark: mode === "dark" || (mode === "system" && systemDark)

    readonly property color window: dark ? "#1e1f22" : "#f0f0f0"
    readonly property color surface: dark ? "#292b30" : "#ffffff"
    readonly property color surfaceSoft: dark ? "#23252a" : "#f7f7f7"
    readonly property color inputBg: dark ? "#16171a" : "#ffffff"
    readonly property color ink: dark ? "#f2f3f5" : "#111111"
    readonly property color inkSoft: dark ? "#c3c7ce" : "#3a3a3a"
    readonly property color muted: dark ? "#a8adb5" : "#5f6368"
    readonly property color disabled: dark ? "#7d838c" : "#8a8a8a"
    readonly property color border: dark ? "#454850" : "#c8c8c8"
    readonly property color accent: dark ? "#2b6cb0" : "#1a5fb4"
    readonly property color accentSoft: dark ? "#2f3f55" : "#dce9f7"
    readonly property color onAccentText: "#ffffff"
    readonly property color highlight: dark ? "#2b6cb0" : "#1a5fb4"
    readonly property color danger: dark ? "#e06c75" : "#b3261e"
    readonly property color warningBg: dark ? "#3a2e00" : "#fff3cd"
    readonly property color warningFg: dark ? "#ffe08a" : "#3a2f00"
    readonly property color warningBorder: dark ? "#b38f00" : "#7a5c00"
    readonly property color success: dark ? "#7bd88f" : "#1b7f3b"
}
