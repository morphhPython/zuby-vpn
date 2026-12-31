import QtQuick
import QtQuick.Controls

AbstractButton {
    id: b
    property bool accent: false
    property bool danger: false
    property bool ghost: false
    property bool small: false
    hoverEnabled: true
    implicitHeight: small ? 30 : 40
    implicitWidth: label.implicitWidth + (small ? 24 : 38)
    background: Rectangle {
        radius: height / 2
        color: b.accent ? (b.down ? "#B0D4FAFF" : (b.hovered ? "#E6A6ECFF" : "#D46FDFFF"))
                        : b.danger ? (b.hovered ? "#33FF7091" : "#1AFF7091")
                        : b.ghost ? (b.hovered ? "#22FFFFFF" : "transparent")
                        : (b.hovered ? "#2EFFFFFF" : "#1AFFFFFF")
        border.width: b.accent || b.ghost ? 0 : 1
        border.color: b.danger ? "#55FF7091" : "#33FFFFFF"
        opacity: b.enabled ? 1.0 : 0.45
    }
    contentItem: Text {
        id: label
        text: b.text
        color: b.accent ? "#071228" : b.danger ? "#FF9BB0" : "#EAF0FF"
        font.pixelSize: b.small ? 11 : 13
        font.weight: b.accent ? Font.DemiBold : Font.Medium
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.NoButton
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
    }
}
