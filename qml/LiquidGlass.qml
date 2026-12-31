import QtQuick

ShaderEffect {
    id: g
    property variant source: null
    property size srcSize: Qt.size(1, 1)
    property vector2d origin: Qt.vector2d(0, 0)
    property size cardSize: Qt.size(width, height)
    property real radius: 24
    property color tint: "#14FFFFFF"
    property real time: 0

    vertexShader: "qrc:/glass.vert.qsb"
    fragmentShader: "qrc:/glass.frag.qsb"
}
