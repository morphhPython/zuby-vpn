import QtQuick

Rectangle {
    id: sw
    property bool checked: false
    signal toggled()
    width: 46
    height: 26
    radius: 13
    color: checked ? "#4D66DBFF" : "#26FFFFFF"
    border.width: 1
    border.color: checked ? "#9966DBFF" : "#33FFFFFF"
    Behavior on color { ColorAnimation { duration: 140 } }
    Rectangle {
        width: 20
        height: 20
        radius: 10
        y: 2
        x: sw.checked ? sw.width - 23 : 3
        color: sw.checked ? "#EAF9FF" : "#C9D2F2"
        Behavior on x { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
    }
    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onClicked: sw.toggled()
    }
}
