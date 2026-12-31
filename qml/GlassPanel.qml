import QtQuick

LiquidGlass {
    id: p
    readonly property var win: Window.window
    source: win ? win.backdropTexture : null
    srcSize: win ? Qt.size(win.width, win.height) : Qt.size(width, height)
    origin: {
        if (!win || !win.backdropShader)
            return Qt.vector2d(0, 0)
        var q = mapToItem(win.backdropShader, 0, 0)
        return Qt.vector2d(q.x, q.y)
    }
    cardSize: Qt.size(width, height)
    time: win ? win.t : 0
    radius: 24
    tint: "#3D10183F"
}
