import QtQuick
import Zenor

// Marca do Zenor (o ícone do aplicativo, desenhado): quadrado azul com um
// monitor e a seta de conexão remota.
Canvas {
    id: root
    property real size: 32
    implicitWidth: size
    implicitHeight: size
    antialiasing: true
    Accessible.role: Accessible.Graphic
    Accessible.name: "Zenor"
    onWidthChanged: requestPaint()

    onPaint: {
        var ctx = getContext("2d")
        ctx.reset()
        var s = width / 128
        ctx.scale(s, s)
        var g = ctx.createLinearGradient(0, 0, 0, 128)
        g.addColorStop(0, Theme.brand)
        g.addColorStop(1, Theme.brandDeep)
        ctx.fillStyle = g
        ctx.beginPath()
        ctx.roundedRect(8, 8, 112, 112, 24, 24)
        ctx.fill()
        ctx.fillStyle = Theme.sessionBackground
        ctx.beginPath()
        ctx.roundedRect(26, 34, 76, 50, 6, 6)
        ctx.fill()
        ctx.fillRect(56, 86, 16, 8)
        ctx.beginPath()
        ctx.roundedRect(44, 94, 40, 6, 3, 3)
        ctx.fill()
        ctx.fillStyle = Theme.sessionText
        ctx.beginPath()
        ctx.roundedRect(31, 39, 66, 40, 3, 3)
        ctx.fill()
        ctx.fillStyle = Theme.brandDeep
        ctx.beginPath()
        ctx.path = "M 44 70 L 44 52 L 62 52 L 62 44 L 78 58 L 62 72 L 62 64 L 52 64 L 52 70 Z"
        ctx.fill()
    }
}
