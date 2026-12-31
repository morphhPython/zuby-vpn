import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window

Window {
    id: win
    width: 1180
    height: 760
    minimumWidth: 1040
    minimumHeight: 700
    visible: true
    title: "Зубы VPN"
    flags: Qt.Window | Qt.FramelessWindowHint
    color: "transparent"

    property color cText: "#F3F6FF"
    property color cSub: "#93A0CC"
    property color cAccent: "#66DBFF"
    property color cViolet: "#A48BFF"
    property color cGreen: "#4AE3A8"
    property color cAmber: "#FFC56E"
    property color cRed: "#FF7091"
    property color cBg: "#070A1E"

    property real t: 0
    property int page: startPage
    property var sourceOptions: []
    property Item backdropShader: bgShader
    property Item backdropTexture: backdrop

    readonly property bool connected: app.state === 2
    readonly property bool connecting: app.state === 1 || app.state === 3
    readonly property int aliveCurrent: app.currentPingState === 2

    // --- helpers ---------------------------------------------------------
    function pingColor(st, ms) {
        if (st === 2)
            return ms < 120 ? "#4AE3A8" : ms < 350 ? "#FFC56E" : "#FF7091"
        if (st === 1)
            return "#66DBFF"
        if (st === 3)
            return "#FF7091"
        return "#93A0CC"
    }
    function pingBg(st) {
        if (st === 2) return "#224AE3A8"
        if (st === 1) return "#2266DBFF"
        if (st === 3) return "#22FF7091"
        return "#14FFFFFF"
    }
    function pingLabel(st, ms) {
        if (st === 1) return "пинг…"
        if (st === 2) return ms + " мс"
        if (st === 3) return "недоступен"
        return "не проверен"
    }
    function fmtSpeed(v) {
        if (!v || v < 1) return "0 КБ/с"
        if (v < 1024) return v.toFixed(0) + " Б/с"
        if (v < 1048576) return (v / 1024).toFixed(1) + " КБ/с"
        if (v < 1073741824) return (v / 1048576).toFixed(1) + " МБ/с"
        return (v / 1073741824).toFixed(2) + " ГБ/с"
    }
    function fmtBytes(v) {
        if (!v || v < 1) return "0 Б"
        if (v < 1024) return v.toFixed(0) + " Б"
        if (v < 1048576) return (v / 1024).toFixed(1) + " КБ"
        if (v < 1073741824) return (v / 1048576).toFixed(1) + " МБ"
        return (v / 1073741824).toFixed(2) + " ГБ"
    }
    function fmtAgo(ts) {
        if (!ts || ts <= 0) return "ещё не скачивалась"
        var d = Math.max(0, Math.floor(Date.now() / 1000 - ts))
        if (d < 60) return "только что"
        if (d < 3600) return Math.floor(d / 60) + " мин назад"
        if (d < 86400) return Math.floor(d / 3600) + " ч назад"
        return Math.floor(d / 86400) + " дн назад"
    }
    function stateTitle() {
        if (app.state === 1) return "Подключение…"
        if (app.state === 2) return "Защита включена"
        if (app.state === 3) return "Отключение…"
        return "Защита выключена"
    }
    function stateSub() {
        if (app.state === 2)
            return (app.currentFlag ? app.currentFlag + "  " : "") + app.currentTitle + "  ·  " + app.currentHostPort
        if (app.state === 1)
            return "поднимаю туннель до " + (app.currentFlag ? app.currentFlag + " " : "") + app.currentTitle
        if (app.state === 3)
            return "гашу туннель…"
        if (!app.engineReady)
            return "движок ещё запускается…"
        return "Лучший сервер выбран — нажми кнопку питания"
    }
    function modeChip() {
        if (app.state === 2)
            return app.mode === 1 ? "TUN · zuby0" : "Прокси · 127.0.0.1:" + app.proxyPort
        if (app.state === 1)
            return "поднимаю туннель"
        if (app.tunEnabled && app.tunAvailable)
            return "режим TUN"
        if (app.tunEnabled && !app.tunAvailable)
            return "прокси (sudo недоступен)"
        return "режим прокси"
    }
    function updateSourceOptions() {
        var arr = [{ id: "", title: "Все источники" }]
        var subs = app.subscriptions
        for (var i = 0; i < subs.length; ++i) {
            if (subs[i].enabled)
                arr.push({ id: subs[i].id, title: subs[i].title })
        }
        win.sourceOptions = arr
        var found = false
        for (var j = 0; j < arr.length; ++j) {
            if (arr[j].id === serverProxy.sourceId)
                found = true
        }
        if (!found)
            serverProxy.sourceId = ""
    }
    function showToast(text) {
        if (!text) return
        if (toastModel.count >= 4)
            toastModel.remove(0)
        toastModel.append({ text: text })
    }
    function refreshNow() {
        app.pingAll()
    }
    function doAddSub() {
        var u = subUrlField.text.trim()
        if (u.length === 0)
            return
        app.addSubscription(u, subNameField.text)
        subUrlField.text = ""
        subNameField.text = ""
    }

    Component.onCompleted: updateSourceOptions()
    Connections {
        target: app
        function onToast(text) { win.showToast(text) }
        function onSubscriptionsChanged() { win.updateSourceOptions() }
    }

    // --- background ------------------------------------------------------
    ShaderEffect {
        id: bgShader
        anchors.fill: parent
        property real time: win.t
        property size res: Qt.size(win.width, win.height)
        property real corner: 26
        vertexShader: "qrc:/bg.vert.qsb"
        fragmentShader: "qrc:/bg.frag.qsb"
    }
    ShaderEffectSource {
        id: backdrop
        sourceItem: bgShader
        live: true
        smooth: true
        textureSize: Qt.size(Math.max(2, Math.round(win.width * 0.55)), Math.max(2, Math.round(win.height * 0.55)))
    }
    FrameAnimation {
        running: true
        onTriggered: win.t += frameTime
    }

    // --- drag strip ------------------------------------------------------
    MouseArea {
        x: sidebar.x + sidebar.width + 4
        y: 0
        width: win.width - x
        height: 42
        z: 3
        onPressed: win.startSystemMove()
    }

    // --- sidebar ---------------------------------------------------------
    Item {
        id: sidebar
        x: 14
        y: 14
        width: 222
        height: win.height - 28
        z: 10

        GlassPanel {
            anchors.fill: parent
            radius: 26
            tint: "#4A0D1436"
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 14
            spacing: 6

            MouseArea {
                Layout.fillWidth: true
                Layout.preferredHeight: 44
                onPressed: win.startSystemMove()
                RowLayout {
                    anchors.fill: parent
                    spacing: 6
                    Image {
                        source: "qrc:/assets/tooth.png"
                        Layout.preferredWidth: 34
                        Layout.preferredHeight: 34
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                        mipmap: true
                    }
                    ColumnLayout {
                        spacing: -2
                        Layout.fillWidth: true
                        Text {
                            text: "Зубы VPN"
                            color: win.cText
                            font.pixelSize: 16
                            font.weight: Font.Bold
                        }
                        Text {
                            text: "улыбка до ушей"
                            color: win.cSub
                            font.pixelSize: 9
                        }
                    }
                    Rectangle {
                        Layout.preferredWidth: 24
                        Layout.preferredHeight: 24
                        radius: 12
                        color: minMa.containsMouse ? "#2AFFFFFF" : "#14FFFFFF"
                        Text {
                            anchors.centerIn: parent
                            text: "–"
                            color: win.cText
                            font.pixelSize: 13
                        }
                        MouseArea {
                            id: minMa
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: app.minimizeWindow()
                        }
                    }
                    Rectangle {
                        Layout.preferredWidth: 24
                        Layout.preferredHeight: 24
                        radius: 12
                        color: closeMa.containsMouse ? "#D9FF5C7A" : "#14FFFFFF"
                        Text {
                            anchors.centerIn: parent
                            text: "✕"
                            color: closeMa.containsMouse ? "#FFFFFF" : win.cText
                            font.pixelSize: 10
                        }
                        MouseArea {
                            id: closeMa
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: app.quitApp()
                        }
                    }
                }
            }

            Item { Layout.preferredHeight: 10 }

            Repeater {
                model: [
                    { label: "Главная", kind: "home" },
                    { label: "Серверы", kind: "globe" },
                    { label: "Подписки", kind: "rss" },
                    { label: "Настройки", kind: "gear" }
                ]
                delegate: Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 46
                    radius: 14
                    color: win.page === index ? "#2A66DBFF" : (navMa.containsMouse ? "#14FFFFFF" : "transparent")
                    border.width: 1
                    border.color: win.page === index ? "#5766DBFF" : "transparent"
                    Rectangle {
                        visible: win.page === index
                        width: 3
                        height: 20
                        radius: 2
                        color: win.cAccent
                        anchors.left: parent.left
                        anchors.leftMargin: 6
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Row {
                        id: navRow
                        anchors.left: parent.left
                        anchors.leftMargin: 20
                        anchors.verticalCenter: parent.verticalCenter
                        height: 22
                        spacing: 12
                        Canvas {
                            width: 20
                            height: 20
                            anchors.verticalCenter: parent.verticalCenter
                            property string kind: modelData.kind
                            property color col: win.page === index ? "#EAF9FF" : "#9AA6D4"
                            onKindChanged: requestPaint()
                            onColChanged: requestPaint()
                            onPaint: {
                                var c = getContext("2d")
                                c.reset()
                                c.strokeStyle = col
                                c.fillStyle = col
                                c.lineWidth = 1.7
                                c.lineCap = "round"
                                c.lineJoin = "round"
                                if (kind === "home") {
                                    c.beginPath()
                                    c.moveTo(2.5, 10)
                                    c.lineTo(10, 3)
                                    c.lineTo(17.5, 10)
                                    c.stroke()
                                    c.beginPath()
                                    c.moveTo(5, 8.5)
                                    c.lineTo(5, 16.5)
                                    c.lineTo(15, 16.5)
                                    c.lineTo(15, 8.5)
                                    c.stroke()
                                } else if (kind === "globe") {
                                    c.beginPath()
                                    c.arc(10, 10, 7.2, 0, Math.PI * 2)
                                    c.stroke()
                                    c.beginPath()
                                    c.ellipse(10, 10, 3.2, 7.2, 0, 0, Math.PI * 2)
                                    c.stroke()
                                    c.beginPath()
                                    c.moveTo(2.8, 10)
                                    c.lineTo(17.2, 10)
                                    c.stroke()
                                } else if (kind === "rss") {
                                    c.beginPath()
                                    c.arc(5, 15, 1.7, 0, Math.PI * 2)
                                    c.fill()
                                    c.beginPath()
                                    c.arc(5, 15, 5.5, -Math.PI / 2, 0)
                                    c.stroke()
                                    c.beginPath()
                                    c.arc(5, 15, 10, -Math.PI / 2, 0)
                                    c.stroke()
                                } else {
                                    c.beginPath()
                                    c.arc(10, 10, 3.2, 0, Math.PI * 2)
                                    c.stroke()
                                    for (var i = 0; i < 8; ++i) {
                                        var a = i * Math.PI / 4
                                        c.beginPath()
                                        c.moveTo(10 + Math.cos(a) * 5.4, 10 + Math.sin(a) * 5.4)
                                        c.lineTo(10 + Math.cos(a) * 7.8, 10 + Math.sin(a) * 7.8)
                                        c.stroke()
                                    }
                                }
                            }
                        }
                        Text {
                            text: modelData.label
                            color: win.page === index ? "#F3F6FF" : win.cSub
                            font.pixelSize: 13
                            font.weight: win.page === index ? Font.DemiBold : Font.Normal
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }
                    MouseArea {
                        id: navMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: win.page = index
                    }
                }
            }

            Item { Layout.fillHeight: true }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 58
                radius: 16
                color: "#1FFFFFFF"
                border.width: 1
                border.color: "#1FFFFFFF"
                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 11
                    spacing: 10
                    Rectangle {
                        Layout.preferredWidth: 9
                        Layout.preferredHeight: 9
                        radius: 5
                        color: app.engineReady ? win.cGreen : win.cAmber
                    }
                    ColumnLayout {
                        spacing: 0
                        Layout.fillWidth: true
                        Text {
                            text: app.engineReady ? "Движок готов" : "Запуск движка…"
                            color: win.cText
                            font.pixelSize: 12
                            font.weight: Font.Medium
                        }
                        Text {
                            text: app.tunAvailable ? "sing-box · TUN доступен" : "sing-box · режим прокси"
                            color: win.cSub
                            font.pixelSize: 10
                        }
                    }
                }
            }
            Text {
                text: "v1.1.2 · Linux / Windows"
                color: "#5F6C99"
                font.pixelSize: 10
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: 2
                Layout.bottomMargin: 2
            }
        }
    }

    // --- content ---------------------------------------------------------
    Item {
        id: contentHost
        x: 14 + 222 + 14
        y: 14
        width: win.width - x - 14
        height: win.height - 28
        z: 10

        StackLayout {
            anchors.fill: parent
            anchors.topMargin: 42
            currentIndex: win.page

            // =========================================================== HOME
            Item {
                id: pageHome
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 16

                    // ---- hero card ----
                    GlassPanel {
                        id: hero
                        Layout.fillWidth: true
                        Layout.preferredHeight: 330
                        radius: 28
                        tint: "#4410183F"

                        Rectangle {
                            x: 12
                            y: hero.height / 2 - 124
                            width: 248
                            height: 248
                            radius: 124
                            color: win.connected ? "#1F4AE3A8" : "#1A66DBFF"
                            opacity: win.connected ? 0.8 + 0.2 * Math.sin(win.t * 2.0) : 0.7
                        }
                        Rectangle {
                            x: 32
                            y: hero.height / 2 - 104
                            width: 208
                            height: 208
                            radius: 104
                            color: win.connected ? "#144AE3A8" : "#146F7BFF"
                        }
                        Image {
                            x: 40
                            width: 192
                            height: 192
                            y: 66 + Math.sin(win.t * 1.6) * (win.connected ? 5 : 3)
                            source: "qrc:/assets/tooth.png"
                            fillMode: Image.PreserveAspectFit
                            smooth: true
                            mipmap: true
                            opacity: win.connected ? 0 : 1
                            Behavior on opacity { NumberAnimation { duration: 220 } }
                            rotation: win.connected ? 0 : Math.sin(win.t * 1.1) * 2.0
                        }
                        Image {
                            x: 40
                            width: 192
                            height: 192
                            y: 66 + Math.sin(win.t * 1.6) * (win.connected ? 5 : 3)
                            source: "qrc:/assets/tooth_happy.png"
                            fillMode: Image.PreserveAspectFit
                            smooth: true
                            mipmap: true
                            opacity: win.connected ? 1 : 0
                            Behavior on opacity { NumberAnimation { duration: 220 } }
                            rotation: win.connected ? Math.sin(win.t * 2.2) * 3.5 : 0
                        }

                        Column {
                            x: 244
                            y: Math.max(36, (hero.height - height) / 2)
                            width: hero.width - 244 - 208
                            spacing: 8

                            Text {
                                text: win.stateTitle()
                                color: win.cText
                                font.pixelSize: 30
                                font.weight: Font.Bold
                            }
                            Text {
                                width: parent.width
                                text: win.stateSub()
                                color: win.connected ? "#BFEFE0" : win.cSub
                                font.pixelSize: 13
                                elide: Text.ElideRight
                            }
                            Item { width: 1; height: 4 }
                            Row {
                                spacing: 8
                                Rectangle {
                                    height: 26
                                    radius: 13
                                    width: modeTxt.implicitWidth + 22
                                    color: "#1ACCEEFF"
                                    border.width: 1
                                    border.color: "#4066DBFF"
                                    Text {
                                        id: modeTxt
                                        anchors.centerIn: parent
                                        text: win.modeChip()
                                        color: "#CFE8FF"
                                        font.pixelSize: 11
                                        font.weight: Font.Medium
                                    }
                                }
                                Rectangle {
                                    height: 26
                                    radius: 13
                                    width: pingChipTxt.implicitWidth + 22
                                    color: win.pingBg(app.currentPingState)
                                    border.width: 1
                                    border.color: win.pingColor(app.currentPingState, app.currentPingMs)
                                    opacity: win.pingColor(app.currentPingState, app.currentPingMs) === "#93A0CC" ? 0.7 : 1
                                    Text {
                                        id: pingChipTxt
                                        anchors.centerIn: parent
                                        text: "пинг: " + win.pingLabel(app.currentPingState, app.currentPingMs)
                                        color: win.pingColor(app.currentPingState, app.currentPingMs)
                                        font.pixelSize: 11
                                        font.weight: Font.Medium
                                    }
                                }
                                Rectangle {
                                    height: 26
                                    radius: 13
                                    width: engTxt.implicitWidth + 22
                                    color: "#14FFFFFF"
                                    border.width: 1
                                    border.color: "#22FFFFFF"
                                    Text {
                                        id: engTxt
                                        anchors.centerIn: parent
                                        text: app.engineReady ? "движок онлайн" : "движок стартует"
                                        color: app.engineReady ? win.cSub : win.cAmber
                                        font.pixelSize: 11
                                    }
                                }
                            }
                            Text {
                                visible: app.lastError.length > 0 && !win.connected
                                width: parent.width
                                text: app.lastError
                                color: "#FF9BB0"
                                font.pixelSize: 11
                                wrapMode: Text.WordWrap
                                maximumLineCount: 2
                                elide: Text.ElideRight
                            }
                            Item { width: 1; height: 2 }
                            Text {
                                visible: app.pingActive
                                text: "Проверяю серверы: " + app.checkedCount + " / " + app.totalCount + "  ·  живых " + app.aliveCount
                                color: win.cSub
                                font.pixelSize: 11
                            }
                            Rectangle {
                                visible: app.pingActive
                                width: parent.width
                                height: 5
                                radius: 3
                                color: "#1FFFFFFF"
                                Rectangle {
                                    height: parent.height
                                    radius: 3
                                    width: parent.width * Math.max(0, Math.min(1, app.pingProgress))
                                    color: win.cAccent
                                    Behavior on width { NumberAnimation { duration: 120 } }
                                }
                            }
                        }

                        // ---- power button ----
                        Item {
                            id: powerWrap
                            x: hero.width - 186
                            y: (hero.height - 176) / 2
                            width: 146
                            height: 146

                            Rectangle {
                                id: pulse1
                                anchors.fill: parent
                                radius: width / 2
                                color: "transparent"
                                border.width: 2
                                border.color: win.connected ? "#804AE3A8" : "#5566DBFF"
                                opacity: 0
                                NumberAnimation on scale {
                                    from: 1.0
                                    to: 1.45
                                    duration: 1900
                                    loops: Animation.Infinite
                                    running: win.connected
                                }
                                SequentialAnimation on opacity {
                                    loops: Animation.Infinite
                                    running: win.connected
                                    NumberAnimation { from: 0.55; to: 0.0; duration: 1900; easing.type: Easing.OutCubic }
                                    PauseAnimation { duration: 1 }
                                }
                            }
                            Rectangle {
                                anchors.fill: parent
                                anchors.margins: -12
                                radius: width / 2
                                color: "transparent"
                                border.width: 1
                                border.color: "#1FFFFFFF"
                            }
                            Rectangle {
                                id: pbtn
                                anchors.fill: parent
                                radius: width / 2
                                scale: pMa.pressed ? 0.95 : (pMa.containsMouse ? 1.035 : 1.0)
                                Behavior on scale { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
                                gradient: Gradient {
                                    GradientStop {
                                        position: 0.0
                                        color: win.connected ? "#5FF0C5" : (win.connecting ? "#FFD37A" : "#74E4FF")
                                    }
                                    GradientStop {
                                        position: 1.0
                                        color: win.connected ? "#3D8BFF" : (win.connecting ? "#FF8B7A" : "#8E7BFF")
                                    }
                                }
                                Rectangle {
                                    anchors.fill: parent
                                    anchors.margins: 6
                                    radius: width / 2
                                    color: "transparent"
                                    border.width: 1
                                    border.color: "#55FFFFFF"
                                }
                                Item {
                                    id: iconSpin
                                    anchors.centerIn: parent
                                    width: 68
                                    height: 68
                                    rotation: 0
                                    Canvas {
                                        id: powerIcon
                                        anchors.fill: parent
                                        property bool busy: win.connecting
                                        onBusyChanged: requestPaint()
                                        onPaint: {
                                            var c = getContext("2d")
                                            c.reset()
                                            c.strokeStyle = "#FFFFFF"
                                            c.lineWidth = 7
                                            c.lineCap = "round"
                                            var cx = 34
                                            var cy = 35
                                            if (busy) {
                                                c.beginPath()
                                                c.arc(cx, cy, 22, 0, Math.PI * 1.45)
                                                c.stroke()
                                            } else {
                                                c.beginPath()
                                                c.arc(cx, cy, 21, -Math.PI / 2 + 0.68, Math.PI * 1.5 - 0.68)
                                                c.stroke()
                                                c.beginPath()
                                                c.moveTo(cx, 9)
                                                c.lineTo(cx, 30)
                                                c.stroke()
                                            }
                                        }
                                    }
                                    RotationAnimator on rotation {
                                        from: 0
                                        to: 360
                                        duration: 850
                                        loops: Animation.Infinite
                                        running: win.connecting
                                    }
                                }
                                MouseArea {
                                    id: pMa
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: app.toggleConnection()
                                }
                            }
                            Text {
                                y: 146 - 4
                                width: powerWrap.width
                                horizontalAlignment: Text.AlignHCenter
                                text: win.connected ? "Отключить" : win.connecting ? "Секунду…" : "Подключить"
                                color: win.cText
                                font.pixelSize: 13
                                font.weight: Font.DemiBold
                            }
                        }
                    }

                    // ---- stats row ----
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 118
                        spacing: 16

                        GlassPanel {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 118
                            radius: 24
                            tint: "#380E1638"
                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 16
                                spacing: 3
                                RowLayout {
                                    Layout.fillWidth: true
                                    Text {
                                        text: "ВНЕШНИЙ IP"
                                        color: win.cSub
                                        font.pixelSize: 10
                                        font.letterSpacing: 1.6
                                        Layout.fillWidth: true
                                    }
                                    ZBtn {
                                        text: "Проверить"
                                        small: true
                                        ghost: true
                                        enabled: win.connected
                                        onClicked: app.probeIp()
                                    }
                                }
                                Text {
                                    text: app.exitIp.length > 0 ? app.exitIp : (app.connected ? "определяю…" : "—")
                                    color: win.cText
                                    font.pixelSize: 20
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    text: win.connected ? "виден сайтам через туннель" : "подключись, чтобы увидеть"
                                    color: win.cSub
                                    font.pixelSize: 10
                                }
                            }
                        }

                        GlassPanel {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 118
                            radius: 24
                            tint: "#380E1638"
                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 16
                                spacing: 3
                                Text {
                                    text: "СКОРОСТЬ"
                                    color: win.cSub
                                    font.pixelSize: 10
                                    font.letterSpacing: 1.6
                                }
                                RowLayout {
                                    spacing: 14
                                    Text {
                                        text: "↓ " + win.fmtSpeed(app.downSpeed)
                                        color: win.cGreen
                                        font.pixelSize: 17
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        text: "↑ " + win.fmtSpeed(app.upSpeed)
                                        color: win.cViolet
                                        font.pixelSize: 17
                                        font.weight: Font.DemiBold
                                    }
                                }
                                Text {
                                    text: "Σ ↓ " + win.fmtBytes(app.totalDown) + "  ·  ↑ " + win.fmtBytes(app.totalUp)
                                    color: win.cSub
                                    font.pixelSize: 10
                                }
                            }
                        }

                        GlassPanel {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 118
                            radius: 24
                            tint: "#380E1638"
                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 16
                                spacing: 3
                                RowLayout {
                                    Layout.fillWidth: true
                                    Text {
                                        text: "СЕРВЕРЫ"
                                        color: win.cSub
                                        font.pixelSize: 10
                                        font.letterSpacing: 1.6
                                        Layout.fillWidth: true
                                    }
                                    ZBtn {
                                        text: app.pingActive ? "иду…" : "Пинг"
                                        small: true
                                        ghost: true
                                        onClicked: app.pingAll()
                                    }
                                }
                                RowLayout {
                                    spacing: 6
                                    Text {
                                        text: app.aliveCount
                                        color: win.cGreen
                                        font.pixelSize: 20
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        text: "живых из " + app.totalCount
                                        color: win.cSub
                                        font.pixelSize: 11
                                        Layout.alignment: Qt.AlignBottom
                                    }
                                }
                                Rectangle {
                                    Layout.fillWidth: true
                                    height: 5
                                    radius: 3
                                    color: "#1FFFFFFF"
                                    Rectangle {
                                        height: parent.height
                                        radius: 3
                                        width: parent.width * Math.max(0, Math.min(1, app.pingProgress))
                                        color: win.cAccent
                                        Behavior on width { NumberAnimation { duration: 120 } }
                                    }
                                }
                                Text {
                                    text: "проверено " + app.checkedCount + " из " + app.totalCount
                                    color: win.cSub
                                    font.pixelSize: 10
                                }
                            }
                        }
                    }

                    // ---- top servers ----
                    GlassPanel {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: 26
                        tint: "#3A0E1638"
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 18
                            spacing: 8
                            RowLayout {
                                Layout.fillWidth: true
                                Text {
                                    text: "Онлайн сейчас"
                                    color: win.cText
                                    font.pixelSize: 14
                                    font.weight: Font.DemiBold
                                    Layout.fillWidth: true
                                }
                                Text {
                                    text: app.pingActive ? "проверяю все серверы…" : "топ по задержке · клик = выбрать"
                                    color: win.cSub
                                    font.pixelSize: 10
                                }
                            }
                            Item {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                Row {
                                    id: topRow
                                    anchors.fill: parent
                                    spacing: 12
                                    visible: app.topServers.length > 0
                                    Repeater {
                                        model: app.topServers
                                        delegate: Rectangle {
                                            width: (topRow.width - 36) / 4
                                            height: topRow.height
                                            radius: 16
                                            color: modelData.selected ? "#2E66DBFF" : "#12FFFFFF"
                                            border.width: 1
                                            border.color: modelData.selected ? "#8066DBFF" : "#1FFFFFFF"
                                            ColumnLayout {
                                                anchors.fill: parent
                                                anchors.margins: 12
                                                spacing: 2
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 6
                                                    Text {
                                                        text: modelData.flag && modelData.flag.length > 0 ? modelData.flag : "🌐"
                                                        font.pixelSize: 18
                                                    }
                                                    Text {
                                                        text: modelData.title
                                                        color: win.cText
                                                        font.pixelSize: 11
                                                        font.weight: Font.DemiBold
                                                        elide: Text.ElideRight
                                                        Layout.fillWidth: true
                                                    }
                                                }
                                                Text {
                                                    text: modelData.host + ":" + modelData.port
                                                    color: win.cSub
                                                    font.pixelSize: 9
                                                    elide: Text.ElideRight
                                                    Layout.fillWidth: true
                                                }
                                                Item { Layout.fillHeight: true }
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    Rectangle {
                                                        width: 62
                                                        height: 22
                                                        radius: 11
                                                        color: "#224AE3A8"
                                                        border.width: 1
                                                        border.color: win.pingColor(2, modelData.ping)
                                                        Text {
                                                            anchors.centerIn: parent
                                                            text: modelData.ping + " мс"
                                                            color: win.pingColor(2, modelData.ping)
                                                            font.pixelSize: 10
                                                            font.weight: Font.DemiBold
                                                        }
                                                    }
                                                    Item { Layout.fillWidth: true }
                                                    Text {
                                                        text: modelData.scheme
                                                        color: "#8FA0D6"
                                                        font.pixelSize: 9
                                                    }
                                                }
                                            }
                                            MouseArea {
                                                anchors.fill: parent
                                                hoverEnabled: true
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: app.selectSourceRow(modelData.row)
                                            }
                                        }
                                    }
                                }
                                Text {
                                    anchors.centerIn: parent
                                    visible: app.topServers.length === 0
                                    text: app.pingActive ? "Идёт проверка серверов…" : "Живых серверов пока нет — нажми «Пропинговать всё»"
                                    color: win.cSub
                                    font.pixelSize: 12
                                }
                            }
                        }
                    }
                }
            }

            // =========================================================== SERVERS
            Item {
                id: pageServers
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 10

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 42
                            radius: 12
                            color: "#1A2450"
                            border.width: 1
                            border.color: searchField.activeFocus ? "#8866DBFF" : "#2EFFFFFF"
                            TextField {
                                id: searchField
                                anchors.fill: parent
                                leftPadding: 14
                                rightPadding: 38
                                verticalAlignment: TextInput.AlignVCenter
                                color: win.cText
                                placeholderText: "Поиск: страна, город, хост, протокол…"
                                placeholderTextColor: "#7381AE"
                                selectionColor: "#4D66DBFF"
                                selectedTextColor: "#FFFFFF"
                                font.pixelSize: 13
                                background: Item {}
                                onTextChanged: serverProxy.filterText = text
                            }
                            Rectangle {
                                visible: searchField.text.length > 0
                                anchors.right: parent.right
                                anchors.rightMargin: 8
                                anchors.verticalCenter: parent.verticalCenter
                                width: 24
                                height: 24
                                radius: 12
                                color: clearMa.containsMouse ? "#2AFFFFFF" : "#14FFFFFF"
                                Text {
                                    anchors.centerIn: parent
                                    text: "✕"
                                    color: win.cSub
                                    font.pixelSize: 9
                                }
                                MouseArea {
                                    id: clearMa
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: searchField.text = ""
                                }
                            }
                        }
                        Text {
                            text: app.pingActive ? "пинг " + app.checkedCount + "/" + app.totalCount : "живых: " + app.aliveCount + " / " + app.totalCount
                            color: win.cSub
                            font.pixelSize: 11
                            Layout.preferredWidth: 130
                            horizontalAlignment: Text.AlignRight
                        }
                        ZBtn {
                            text: app.pingActive ? "Идёт пинг…" : "Пропинговать всё"
                            accent: true
                            onClicked: app.pingAll()
                        }
                    }

                    Flow {
                        Layout.fillWidth: true
                        Layout.preferredHeight: implicitHeight
                        spacing: 8
                        Repeater {
                            model: win.sourceOptions
                            delegate: Rectangle {
                                height: 30
                                radius: 15
                                width: chipLabel.implicitWidth + 26
                                color: serverProxy.sourceId === modelData.id ? "#3366DBFF" : "#1AFFFFFF"
                                border.width: 1
                                border.color: serverProxy.sourceId === modelData.id ? "#8066DBFF" : "#22FFFFFF"
                                Text {
                                    id: chipLabel
                                    anchors.centerIn: parent
                                    text: modelData.title
                                    color: serverProxy.sourceId === modelData.id ? "#EAF9FF" : win.cSub
                                    font.pixelSize: 11
                                    font.weight: serverProxy.sourceId === modelData.id ? Font.DemiBold : Font.Normal
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: serverProxy.sourceId = modelData.id
                                }
                            }
                        }
                    }

                    GlassPanel {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: 24
                        tint: "#4A0B1230"

                        ListView {
                            id: serverList
                            anchors.fill: parent
                            anchors.margins: 10
                            clip: true
                            spacing: 4
                            model: serverProxy
                            boundsBehavior: Flickable.StopAtBounds
                            ScrollBar.vertical: ScrollBar {
                                id: sbar
                                policy: ScrollBar.AsNeeded
                                contentItem: Rectangle {
                                    implicitWidth: 6
                                    radius: 3
                                    color: sbar.pressed ? "#8866DBFF" : "#33FFFFFF"
                                    opacity: sbar.active ? 1.0 : 0.35
                                }
                            }
                            delegate: Rectangle {
                                id: rowRoot
                                required property int index
                                required property string title
                                required property string flag
                                required property string host
                                required property int port
                                required property string schemeLabel
                                required property string sourceTitle
                                required property int ping
                                required property int pingState
                                required property bool selected

                                width: serverList.width - 8
                                height: 58
                                radius: 14
                                color: selected ? "#3066DBFF" : (rowMa.containsMouse ? "#16FFFFFF" : (index % 2 === 1 ? "#07FFFFFF" : "transparent"))
                                border.width: 1
                                border.color: selected ? "#8066DBFF" : "transparent"

                                MouseArea {
                                    id: rowMa
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    acceptedButtons: Qt.LeftButton
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: app.selectProxyRow(index)
                                    onDoubleClicked: app.toggleConnection()
                                }
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 12
                                    anchors.rightMargin: 10
                                    spacing: 12
                                    Text {
                                        text: rowRoot.flag && rowRoot.flag.length > 0 ? rowRoot.flag : "🌐"
                                        font.pixelSize: 22
                                        Layout.preferredWidth: 32
                                        horizontalAlignment: Text.AlignHCenter
                                    }
                                    ColumnLayout {
                                        spacing: 1
                                        Layout.fillWidth: true
                                        Text {
                                            Layout.fillWidth: true
                                            text: rowRoot.title
                                            color: win.cText
                                            font.pixelSize: 13
                                            font.weight: Font.DemiBold
                                            elide: Text.ElideRight
                                        }
                                        Text {
                                            Layout.fillWidth: true
                                            text: rowRoot.host + ":" + rowRoot.port + "  ·  " + rowRoot.sourceTitle
                                            color: win.cSub
                                            font.pixelSize: 10
                                            elide: Text.ElideRight
                                        }
                                    }
                                    Rectangle {
                                        visible: rowRoot.selected
                                        Layout.preferredWidth: 20
                                        Layout.preferredHeight: 20
                                        radius: 10
                                        color: "#3366DBFF"
                                        border.width: 1
                                        border.color: win.cAccent
                                        Text {
                                            anchors.centerIn: parent
                                            text: "✓"
                                            color: "#EAF9FF"
                                            font.pixelSize: 10
                                        }
                                    }
                                    Rectangle {
                                        Layout.preferredWidth: schemeTxt.implicitWidth + 18
                                        Layout.preferredHeight: 24
                                        radius: 12
                                        color: "#1AFFFFFF"
                                        border.width: 1
                                        border.color: "#22FFFFFF"
                                        Text {
                                            id: schemeTxt
                                            anchors.centerIn: parent
                                            text: rowRoot.schemeLabel
                                            color: "#B9C5EE"
                                            font.pixelSize: 10
                                            font.letterSpacing: 0.4
                                        }
                                    }
                                    Rectangle {
                                        Layout.preferredWidth: 92
                                        Layout.preferredHeight: 26
                                        radius: 13
                                        color: win.pingBg(rowRoot.pingState)
                                        border.width: 1
                                        border.color: win.pingColor(rowRoot.pingState, rowRoot.ping)
                                        opacity: rowRoot.pingState === 0 ? 0.6 : 1.0
                                        Text {
                                            anchors.centerIn: parent
                                            text: win.pingLabel(rowRoot.pingState, rowRoot.ping)
                                            color: win.pingColor(rowRoot.pingState, rowRoot.ping)
                                            font.pixelSize: 10
                                            font.weight: Font.DemiBold
                                        }
                                    }
                                    ZBtn {
                                        text: "Пинг"
                                        small: true
                                        ghost: true
                                        onClicked: app.pingOne(rowRoot.index)
                                    }
                                }
                            }
                        }
                        Text {
                            anchors.centerIn: parent
                            visible: serverList.count === 0
                            text: "Ничего не найдено"
                            color: win.cSub
                            font.pixelSize: 13
                        }
                    }
                }
            }

            // =========================================================== SUBSCRIPTIONS
            Item {
                id: pageSubs
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 12

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text {
                            text: "Подписки"
                            color: win.cText
                            font.pixelSize: 22
                            font.weight: Font.Bold
                            Layout.fillWidth: true
                        }
                        Text {
                            text: "обновление раз в 6 часов"
                            color: win.cSub
                            font.pixelSize: 11
                        }
                        ZBtn {
                            text: "Обновить сейчас"
                            onClicked: app.refreshSubscriptions()
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 74
                        radius: 18
                        color: "#1A1A2A5C"
                        border.width: 1
                        border.color: "#26FFFFFF"
                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 10
                            ZField {
                                id: subUrlField
                                Layout.fillWidth: true
                                placeholderText: "https://… ссылка на подписку (vless / vmess / trojan / ss / hy2 / base64)"
                                onAccepted: win.doAddSub()
                            }
                            ZField {
                                id: subNameField
                                Layout.preferredWidth: 190
                                placeholderText: "Название (необязательно)"
                                onAccepted: win.doAddSub()
                            }
                            ZBtn {
                                id: addSubBtn
                                text: "Добавить"
                                accent: true
                                onClicked: win.doAddSub()
                            }
                        }
                    }

                    ListView {
                        id: subList
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 10
                        model: app.subscriptions
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar {
                            id: subBar
                            policy: ScrollBar.AsNeeded
                            contentItem: Rectangle {
                                implicitWidth: 6
                                radius: 3
                                color: subBar.pressed ? "#8866DBFF" : "#33FFFFFF"
                                opacity: subBar.active ? 1.0 : 0.35
                            }
                        }
                        delegate: Rectangle {
                            width: subList.width - 8
                            height: 92
                            radius: 18
                            color: modelData.enabled ? "#1A1A2A5C" : "#0E142E"
                            border.width: 1
                            border.color: modelData.enabled ? "#26FFFFFF" : "#14FFFFFF"
                            opacity: modelData.enabled ? 1.0 : 0.65
                            RowLayout {
                                anchors.fill: parent
                                anchors.margins: 16
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 3
                                    RowLayout {
                                        spacing: 8
                                        Text {
                                            text: modelData.title
                                            color: win.cText
                                            font.pixelSize: 14
                                            font.weight: Font.DemiBold
                                        }
                                        Rectangle {
                                            visible: modelData.builtin
                                            width: 74
                                            height: 18
                                            radius: 9
                                            color: "#1F66DBFF"
                                            Text {
                                                anchors.centerIn: parent
                                                text: "встроенная"
                                                color: "#A9D8FF"
                                                font.pixelSize: 9
                                            }
                                        }
                                        Rectangle {
                                            width: stTxt.implicitWidth + 16
                                            height: 18
                                            radius: 9
                                            color: modelData.status === "error" ? "#22FF7091" : modelData.status === "loading" ? "#22FFC56E" : "#224AE3A8"
                                            Text {
                                                id: stTxt
                                                anchors.centerIn: parent
                                                text: modelData.status === "error" ? "ошибка" : modelData.status === "loading" ? "загрузка…" : (modelData.count + " конфигов")
                                                color: modelData.status === "error" ? "#FF9BB0" : modelData.status === "loading" ? win.cAmber : win.cGreen
                                                font.pixelSize: 9
                                                font.weight: Font.DemiBold
                                            }
                                        }
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: modelData.url.indexOf("qrc:") === 0
                                              ? "встроено в приложение · проверено при сборке"
                                              : modelData.url
                                        color: win.cSub
                                        font.pixelSize: 11
                                        elide: Text.ElideMiddle
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: modelData.url.indexOf("qrc:") === 0
                                              ? "офлайн-резерв: работает даже без интернета при старте"
                                              : (modelData.status === "error" && modelData.error ? modelData.error + "  ·  " : "") + "обновлена " + win.fmtAgo(modelData.updatedAt)
                                        color: modelData.status === "error" ? "#FF9BB0" : "#7381AE"
                                        font.pixelSize: 10
                                        elide: Text.ElideRight
                                    }
                                }
                                ZSwitch {
                                    checked: modelData.enabled
                                    onToggled: app.setSubscriptionEnabled(modelData.id, !modelData.enabled)
                                }
                                ZBtn {
                                    text: "Удалить"
                                    small: true
                                    danger: true
                                    visible: modelData.id !== "builtin-seed" && modelData.id !== "builtin-feed"
                                    onClicked: app.removeSubscription(modelData.id)
                                }
                            }
                        }
                    }
                }
            }

            // =========================================================== SETTINGS
            Item {
                id: pageSettings
                ScrollView {
                    anchors.fill: parent
                    clip: true
                    contentWidth: availableWidth
                    ScrollBar.vertical: ScrollBar {
                        id: setBar
                        policy: ScrollBar.AsNeeded
                        contentItem: Rectangle {
                            implicitWidth: 6
                            radius: 3
                            color: setBar.pressed ? "#8866DBFF" : "#33FFFFFF"
                            opacity: setBar.active ? 1.0 : 0.35
                        }
                    }
                    ColumnLayout {
                        width: parent.width - 8
                        spacing: 14

                        // connection card
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: connCol.implicitHeight + 36
                            radius: 20
                            color: "#1A1A2A5C"
                            border.width: 1
                            border.color: "#26FFFFFF"
                            ColumnLayout {
                                id: connCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 18
                                spacing: 14
                                Text {
                                    text: "Подключение"
                                    color: win.cText
                                    font.pixelSize: 15
                                    font.weight: Font.DemiBold
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 12
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 1
                                        Text {
                                            text: "TUN-режим (весь трафик системы)"
                                            color: win.cText
                                            font.pixelSize: 13
                                        }
                                        Text {
                                            Layout.fillWidth: true
                                            text: app.tunAvailable
                                                  ? "Поднимает интерфейс zuby0 через sudo — весь трафик, включая приложения вне прокси, идёт в туннель."
                                                  : "sudo -n недоступен: будет использован локальный прокси 127.0.0.1:" + app.proxyPort + " (настрой его в браузере/системе вручную)."
                                            color: app.tunAvailable ? win.cSub : win.cAmber
                                            font.pixelSize: 11
                                            wrapMode: Text.WordWrap
                                        }
                                    }
                                    ZSwitch {
                                        checked: app.tunEnabled
                                        onToggled: app.tunEnabled = !app.tunEnabled
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 12
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 1
                                        Text {
                                            text: "Авто-выбор лучшего сервера"
                                            color: win.cText
                                            font.pixelSize: 13
                                        }
                                        Text {
                                            text: "После пинга выбирает самый быстрый живой сервер, следит за соединением и сам уходит на резервный, если сервер перестал отвечать. Ручной выбор отключает авто-режим."
                                            color: win.cSub
                                            font.pixelSize: 11
                                            wrapMode: Text.WordWrap
                                            Layout.fillWidth: true
                                        }
                                    }
                                    ZSwitch {
                                        checked: app.autoSelect
                                        onToggled: app.autoSelect = !app.autoSelect
                                    }
                                }
                            }
                        }

                        // bypass card
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: dpiCol.implicitHeight + 36
                            radius: 20
                            color: "#1A1A2A5C"
                            border.width: 1
                            border.color: "#26FFFFFF"
                            ColumnLayout {
                                id: dpiCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 18
                                spacing: 14
                                Text {
                                    text: "Обход DPI и блокировок"
                                    color: win.cText
                                    font.pixelSize: 15
                                    font.weight: Font.DemiBold
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 12
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 1
                                        Text {
                                            text: "Фрагментация TLS"
                                            color: win.cText
                                            font.pixelSize: 13
                                        }
                                        Text {
                                            text: "Режет ClientHello на части (fragment + record_fragment). Помогает на TLS-серверах против DPI, для REALITY не применяется. Перезапускает движок."
                                            color: win.cSub
                                            font.pixelSize: 11
                                            wrapMode: Text.WordWrap
                                            Layout.fillWidth: true
                                        }
                                    }
                                    ZSwitch {
                                        checked: app.fragmentEnabled
                                        onToggled: app.fragmentEnabled = !app.fragmentEnabled
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 12
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 1
                                        Text {
                                            text: "MUX (h2mux)"
                                            color: win.cText
                                            font.pixelSize: 13
                                        }
                                        Text {
                                            text: "Несколько соединений в одном HTTP/2-потоке. Иногда ускоряет загрузку страниц, иногда ломает UDP-сайты. Перезапускает движок."
                                            color: win.cSub
                                            font.pixelSize: 11
                                            wrapMode: Text.WordWrap
                                            Layout.fillWidth: true
                                        }
                                    }
                                    ZSwitch {
                                        checked: app.muxEnabled
                                        onToggled: app.muxEnabled = !app.muxEnabled
                                    }
                                }
                            }
                        }

                        // proxy card
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: proxyCol.implicitHeight + 36
                            radius: 20
                            color: "#1A1A2A5C"
                            border.width: 1
                            border.color: "#26FFFFFF"
                            ColumnLayout {
                                id: proxyCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 18
                                spacing: 10
                                Text {
                                    text: "Локальный прокси"
                                    color: win.cText
                                    font.pixelSize: 15
                                    font.weight: Font.DemiBold
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 10
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 40
                                        radius: 12
                                        color: "#12204A"
                                        border.width: 1
                                        border.color: "#22FFFFFF"
                                        Text {
                                            anchors.left: parent.left
                                            anchors.leftMargin: 14
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: "SOCKS5 / HTTP   " + app.proxyAddress()
                                            color: win.cText
                                            font.pixelSize: 12
                                        }
                                    }
                                    ZBtn {
                                        text: "Копировать"
                                        onClicked: app.copyText(app.proxyAddress())
                                    }
                                }
                                Text {
                                    text: "Работает всегда, даже без TUN: укажи 127.0.0.1:" + app.proxyPort + " как SOCKS5/HTTP-прокси в приложениях, где нужен точечный обход."
                                    color: win.cSub
                                    font.pixelSize: 11
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }
                            }
                        }

                        // about card
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: aboutCol.implicitHeight + 36
                            radius: 20
                            color: "#1A1A2A5C"
                            border.width: 1
                            border.color: "#26FFFFFF"
                            ColumnLayout {
                                id: aboutCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 18
                                spacing: 6
                                Text {
                                    text: "О приложении"
                                    color: win.cText
                                    font.pixelSize: 15
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    text: "Зубы VPN 1.1.2 · Qt 6 · движок sing-box 1.14.12"
                                    color: win.cSub
                                    font.pixelSize: 11
                                }
                                Text {
                                    text: "Подписки: проверенный офлайн-набор + встроенные публичные списки + свои ссылки. Каждый конфиг проверяется движком до включения, битые отбрасываются по одному. Флаги стран рисуются эмодзи, шрифт Noto Color Emoji."
                                    color: win.cSub
                                    font.pixelSize: 11
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // --- toasts ----------------------------------------------------------
    ListModel { id: toastModel }
    Column {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 26
        spacing: 8
        z: 500
        Repeater {
            model: toastModel
            delegate: Rectangle {
                width: toastTxt.implicitWidth + 44
                height: 40
                radius: 20
                color: "#E60B1230"
                border.width: 1
                border.color: "#40FFFFFF"
                opacity: 0
                Component.onCompleted: opacity = 1
                Behavior on opacity { NumberAnimation { duration: 160 } }
                Text {
                    id: toastTxt
                    anchors.centerIn: parent
                    text: model.text
                    color: "#F2F6FF"
                    font.pixelSize: 12
                }
                Timer {
                    interval: 2800
                    running: true
                    onTriggered: toastModel.remove(index)
                }
            }
        }
    }
}
