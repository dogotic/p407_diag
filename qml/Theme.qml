pragma Singleton
import QtQuick

QtObject {
    readonly property bool dark: Application.styleHints.colorScheme === Qt.Dark
    readonly property color page: dark ? "#0b0b0b" : "#f9f9f9"
    readonly property color surface: dark ? "#191919" : "#ffffff"
    readonly property color ink: dark ? "#efefef" : "#191919"
    readonly property color ink2: dark ? "#9c9c9c" : "#666666"
    readonly property color grid: dark ? "#303030" : "#e7e7e7"
    readonly property color border: dark ? "#474747" : "#c2c2c2"
    readonly property color accent: dark ? "#338ced" : "#257de0"
    readonly property color highlight: dark ? "#1d3550" : "#d9eafd"
    readonly property color good: "#0aac23"
    readonly property color warning: "#fbb315"
    readonly property color critical: "#dc3c3d"
}
