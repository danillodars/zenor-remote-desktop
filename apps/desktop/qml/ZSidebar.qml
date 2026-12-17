import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Barra lateral de seções (editor de conexão, ajuda, preferências): lista
// de { title, icon } com a seção atual destacada. Setas mudam de seção.
ListView {
    id: root
    property bool compact: false   // só os ícones (janela estreita)
    signal selected(int index)

    implicitWidth: 200
    implicitHeight: contentHeight
    spacing: 2
    clip: true
    interactive: false
    keyNavigationEnabled: true
    activeFocusOnTab: true
    highlightFollowsCurrentItem: false
    Accessible.role: Accessible.PageTabList
    onCurrentIndexChanged: selected(currentIndex)

    delegate: ItemDelegate {
        id: entry
        required property int index
        required property var modelData
        width: ListView.view.width
        implicitHeight: Theme.controlHeight + 4
        leftPadding: Theme.space3
        hoverEnabled: true
        focusPolicy: Qt.NoFocus
        highlighted: ListView.isCurrentItem
        Accessible.role: Accessible.PageTab
        Accessible.name: modelData.title
        Accessible.selected: highlighted
        onClicked: root.currentIndex = index
        ToolTip.text: modelData.title
        ToolTip.visible: root.compact && hovered
        contentItem: RowLayout {
            spacing: Theme.space3
            ZIcon {
                name: entry.modelData.icon
                size: Theme.iconSmall + 2
                color: entry.highlighted ? Theme.accent : Theme.textMuted
            }
            Label {
                visible: !root.compact
                text: entry.modelData.title
                color: Theme.text
                font.pointSize: Theme.fontBody
                font.weight: entry.highlighted ? Font.DemiBold : Font.Normal
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
        }
        background: Rectangle {
            radius: Theme.radius
            color: entry.highlighted ? Theme.selection : entry.hovered ? Theme.surfaceHover : "transparent"
            border.width: entry.highlighted && root.activeFocus ? 2 : 0
            border.color: Theme.focus
        }
    }
}
