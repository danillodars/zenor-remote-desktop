import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Seleção com rótulo opcional e dica com o nome do MSTSC.
ColumnLayout {
    id: root
    property string label: ""
    property string helpText: ""
    property string optionKey: ""
    property string mstscName: ""
    property string helpTip: ""   // dica "?" ao lado do rótulo (AJU-02)
    property alias model: box.model
    property alias currentIndex: box.currentIndex
    property alias box: box
    property alias textRole: box.textRole
    signal activated(int index)

    spacing: Theme.space1

    RowLayout {
        visible: root.label !== ""
        spacing: Theme.space1
        Layout.fillWidth: true
        ZText {
            text: root.label
            font.weight: Font.Medium
            Layout.fillWidth: true
        }
        ZHelpTip {
            visible: root.helpTip !== ""
            tip: root.helpTip
            topic: root.label
        }
    }
    ComboBox {
        id: box
        Layout.fillWidth: true
        implicitHeight: Theme.controlHeight
        font.pointSize: Theme.fontBody
        hoverEnabled: true
        Accessible.name: root.label
        Accessible.description: root.helpText
        onActivated: function(index) { root.activated(index) }
        ToolTip.text: root.mstscName !== "" ? qsTr("No Windows: %1").arg(root.mstscName) : ""
        ToolTip.visible: hovered && root.mstscName !== "" && !popup.visible
        ToolTip.delay: 800
        contentItem: Label {
            leftPadding: Theme.space3
            rightPadding: Theme.space2
            text: box.displayText
            color: box.enabled ? Theme.text : Theme.textDisabled
            font: box.font
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        indicator: ZIcon {
            x: box.width - width - Theme.space2
            y: (box.height - height) / 2
            name: "chevron-down"
            size: Theme.iconSmall
            color: box.enabled ? Theme.textMuted : Theme.textDisabled
        }
        background: Rectangle {
            radius: Theme.radius
            color: box.enabled ? (box.hovered ? Theme.surfaceHover : Theme.surface) : Theme.surfaceAlt
            border.width: box.visualFocus ? 2 : 1
            border.color: box.visualFocus ? Theme.focus : Theme.borderStrong
        }
    }
    ZText {
        visible: root.helpText !== ""
        text: root.helpText
        role: "caption"
        muted: true
        Layout.fillWidth: true
    }
}
