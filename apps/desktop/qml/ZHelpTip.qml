import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Dica "?" ao lado de uma opção difícil (PRD do redesenho, AJU-02): abre
// um balão curto ao clicar ou com Enter/Espaço.
ToolButton {
    id: root
    property string tip: ""
    property string topic: ""

    implicitWidth: 24
    implicitHeight: 24
    padding: 2
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    Accessible.name: topic !== "" ? qsTr("Ajuda sobre %1").arg(topic) : qsTr("Ajuda")
    Accessible.description: tip
    onClicked: bubble.visible ? bubble.close() : bubble.open()

    contentItem: ZIcon {
        name: "help"
        size: 16
        color: root.hovered || bubble.visible ? Theme.accent : Theme.textMuted
    }
    background: Rectangle {
        radius: 12
        color: root.hovered ? Theme.surfaceHover : "transparent"
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.focus
    }

    Popup {
        id: bubble
        y: root.height + 4
        x: Math.min(0, -width / 2 + root.width / 2)
        width: Math.min(320, Math.max(200, implicitContentWidth + leftPadding + rightPadding))
        padding: Theme.space3
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle {
            color: Theme.surface
            radius: Theme.radius
            border.color: Theme.borderStrong
        }
        contentItem: ZText {
            text: root.tip
            width: 296
        }
    }
}
