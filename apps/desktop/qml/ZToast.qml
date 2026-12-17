import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Aviso temporário no rodapé, com ação opcional ("Desfazer", INI-05).
Popup {
    id: root
    property string text: ""
    property string actionText: ""
    property int timeout: 10000
    signal actionTriggered()

    function show(message, action) {
        text = message
        actionText = action !== undefined ? action : ""
        open()
        timer.restart()
    }

    x: parent ? (parent.width - width) / 2 : 0
    y: parent ? parent.height - height - Theme.space5 : 0
    width: Math.min(parent ? parent.width - 2 * Theme.space5 : 480, implicitContentWidth + 2 * Theme.space4)
    padding: Theme.space3
    leftPadding: Theme.space4
    rightPadding: Theme.space2
    closePolicy: Popup.CloseOnEscape
    modal: false
    focus: false

    Timer {
        id: timer
        interval: root.timeout
        onTriggered: root.close()
    }

    background: Rectangle {
        radius: Theme.radius
        color: Theme.dark ? Theme.surfaceHover : Theme.text
    }
    contentItem: RowLayout {
        spacing: Theme.space3
        Label {
            text: root.text
            color: Theme.dark ? Theme.text : Theme.surface
            font.pointSize: Theme.fontBody
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            Layout.maximumWidth: 420
            Accessible.role: Accessible.AlertMessage
        }
        Button {
            id: action
            visible: root.actionText !== ""
            text: root.actionText
            flat: true
            hoverEnabled: true
            Accessible.name: root.actionText
            onClicked: {
                root.close()
                root.actionTriggered()
            }
            contentItem: Label {
                text: action.text
                color: Theme.dark ? Theme.accent : Theme.selection
                font.pointSize: Theme.fontBody
                font.weight: Font.DemiBold
            }
            background: Rectangle {
                radius: Theme.radius
                color: action.hovered ? (Theme.dark ? Theme.surfacePressed : Theme.textMuted) : "transparent"
                border.width: action.visualFocus ? 2 : 0
                border.color: Theme.focus
            }
        }
    }
}
