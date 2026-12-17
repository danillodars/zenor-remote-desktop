import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Linha de lista: ícone, título, linha secundária e itens à direita
// ('trailing'). Clique, duplo clique e menu de contexto.
ItemDelegate {
    id: root
    property string iconName: ""
    property color iconColor: Theme.textMuted
    property string title: ""
    property string subtitle: ""
    property string meta: ""
    property alias trailing: trail.data
    property alias leading: lead.data
    signal contextMenuRequested(real x, real y)

    implicitHeight: Math.max(52, content.implicitHeight + topPadding + bottomPadding)
    leftPadding: Theme.space3
    rightPadding: Theme.space2
    topPadding: Theme.space2
    bottomPadding: Theme.space2
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.name: title + (subtitle !== "" ? ", " + subtitle : "") + (meta !== "" ? ", " + meta : "")

    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: function(point) { root.contextMenuRequested(point.position.x, point.position.y) }
    }
    Keys.onMenuPressed: root.contextMenuRequested(root.width / 2, root.height / 2)

    contentItem: RowLayout {
        id: content
        spacing: Theme.space3
        RowLayout {
            id: lead
            spacing: 0
            Layout.fillWidth: false // só o texto cresce; senão os ícones desalinham
        }
        ZIcon {
            visible: root.iconName !== ""
            name: root.iconName
            color: root.iconColor
        }
        ColumnLayout {
            spacing: 1
            Layout.fillWidth: true
            Label {
                text: root.title
                color: Theme.text
                font.pointSize: Theme.fontBody
                font.weight: Font.Medium
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            Label {
                visible: root.subtitle !== ""
                text: root.subtitle
                color: Theme.textMuted
                font.pointSize: Theme.fontCaption
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
        }
        Label {
            visible: root.meta !== ""
            text: root.meta
            color: Theme.textMuted
            font.pointSize: Theme.fontCaption
        }
        RowLayout {
            id: trail
            spacing: 0
            Layout.fillWidth: false
        }
    }
    background: Rectangle {
        radius: Theme.radius
        color: root.down ? Theme.surfacePressed : root.highlighted ? Theme.selection
             : root.hovered ? Theme.surfaceHover : "transparent"
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.focus
    }
}
