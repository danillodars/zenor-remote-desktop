import QtQuick
import Zenor
import "Icons.js" as Icons

// Ícone do conjunto do Zenor (Icons.js), desenhado na cor pedida: segue o
// tema sem arquivos de imagem por cor (PRD do redesenho, VIS-03).
Canvas {
    id: root
    property string name: ""
    property color color: Theme.text
    property real size: Theme.iconSize

    implicitWidth: size
    implicitHeight: size
    antialiasing: true
    Accessible.ignored: true

    onNameChanged: requestPaint()
    onColorChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()

    onPaint: {
        var ctx = getContext("2d")
        ctx.reset()
        if (!Icons.has(root.name) || width <= 0 || height <= 0)
            return
        var scale = Math.min(width, height) / 24
        ctx.translate((width - 24 * scale) / 2, (height - 24 * scale) / 2)
        ctx.scale(scale, scale)
        ctx.lineWidth = 2
        ctx.lineCap = "round"
        ctx.lineJoin = "round"
        ctx.strokeStyle = root.color
        ctx.fillStyle = root.color
        var list = Icons.paths[root.name]
        for (var i = 0; i < list.length; ++i) {
            var d = list[i]
            ctx.beginPath()
            if (d.indexOf("f:") === 0) {
                ctx.path = d.substring(2)
                ctx.fill()
            } else {
                ctx.path = d
                ctx.stroke()
            }
        }
    }
}
