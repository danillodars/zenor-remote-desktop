import QtQuick
import QtQuick.Controls
import Zenor

// Botão só com ícone. 'label' é obrigatório na prática: vira o nome para
// o leitor de tela e a dica (ACE-02).
ToolButton {
    id: root
    property string iconName: ""
    property string label: ""
    property color iconColor: Theme.text
    property real iconSize: Theme.iconSize
    property bool sessionStyle: false   // sobre a barra escura da sessão

    implicitWidth: Math.max(Theme.targetSize + 4, iconSize + 16)
    implicitHeight: Math.max(Theme.targetSize + 4, iconSize + 16)
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    Accessible.name: label
    ToolTip.text: label
    ToolTip.visible: hovered && label !== ""
    ToolTip.delay: 500

    contentItem: Item {
        ZIcon {
            anchors.centerIn: parent
            name: root.iconName
            size: root.iconSize
            color: root.enabled ? root.iconColor : Theme.textDisabled
        }
    }
    background: Rectangle {
        radius: Theme.radius
        color: root.down ? (root.sessionStyle ? Theme.sessionPressed : Theme.surfacePressed)
             : (root.hovered || root.checked) ? (root.sessionStyle ? Theme.sessionHover : Theme.surfaceHover)
             : "transparent"
        Rectangle {
            anchors.fill: parent
            anchors.margins: -2
            radius: Theme.radius + 2
            color: "transparent"
            border.width: 2
            border.color: root.sessionStyle ? Theme.sessionAccent : Theme.focus
            visible: root.visualFocus
        }
    }
}
