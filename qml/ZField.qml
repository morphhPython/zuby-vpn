import QtQuick
import QtQuick.Controls

TextField {
    id: f
    color: "#F3F6FF"
    placeholderTextColor: "#7381AE"
    selectionColor: "#4D66DBFF"
    selectedTextColor: "#FFFFFF"
    font.pixelSize: 13
    leftPadding: 14
    rightPadding: 14
    topPadding: 10
    bottomPadding: 10
    background: Rectangle {
        radius: 12
        color: "#1A2450"
        border.width: 1
        border.color: f.activeFocus ? "#8866DBFF" : "#2EFFFFFF"
    }
}
