import QtQuick
import QtQuick.Window
import Zenor

// Janela de tela inteira de um monitor extra numa sessão multimonitor
// (PRD TEL-11): mostra a região do desktop remoto que corresponde a este
// monitor. Funciona em X11 e em Wayland (uma janela por monitor).
Window {
    id: root
    required property SessionViewModel session
    required property var layout

    color: Theme.sessionBackground
    title: session.title
    screen: Qt.application.screens[layout.screen]

    Component.onCompleted: root.showFullScreen()

    SessionItem {
        anchors.fill: parent
        session: root.session
        viewport: Qt.rect(root.layout.x, root.layout.y, root.layout.width, root.layout.height)
        fitToWindow: true
        drivesResolution: false
        visible: root.session.hasFrame
    }
}
