import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Interruptor com título e explicação, para ligar/desligar recursos.
Switch {
    id: root
    property string description: ""
    property string optionKey: ""
    property string mstscName: ""
    property string helpTip: ""
    readonly property string plainText: text.replace(/&&/g, "\u0001").replace(/&/g, "").replace(/\u0001/g, "&")

    spacing: Theme.space3
    padding: Theme.space1
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.name: plainText
    Accessible.description: description
    ToolTip.text: mstscName !== "" ? qsTr("No Windows: %1").arg(mstscName) : ""
    ToolTip.visible: hovered && mstscName !== ""
    ToolTip.delay: 800

    indicator: Rectangle {
        implicitWidth: 38
        implicitHeight: 22
        x: root.width - width - root.rightPadding
        y: root.topPadding + 1
        radius: 11
        color: root.checked ? (root.enabled ? Theme.accent : Theme.textDisabled) : Theme.surfaceAlt
        border.width: root.checked ? 0 : 1.5
        border.color: root.enabled ? Theme.borderStrong : Theme.textDisabled
        Rectangle {
            width: 16
            height: 16
            radius: 8
            y: 3
            x: root.checked ? parent.width - width - 3 : 3
            color: root.checked ? Theme.textOnAccent : (root.enabled ? Theme.borderStrong : Theme.textDisabled)
            Behavior on x { NumberAnimation { duration: Theme.animationFast } }
        }
        Rectangle {
            anchors.fill: parent
            anchors.margins: -3
            radius: 14
            color: "transparent"
            border.width: 2
            border.color: Theme.focus
            visible: root.visualFocus
        }
    }
    contentItem: ColumnLayout {
        spacing: 2
        RowLayout {
            spacing: Theme.space1
            Layout.rightMargin: root.indicator.width + root.spacing
            Label {
                text: root.plainText
                color: root.enabled ? Theme.text : Theme.textDisabled
                font.pointSize: Theme.fontBody
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            ZHelpTip {
                visible: root.helpTip !== ""
                tip: root.helpTip
                topic: root.plainText
            }
        }
        Label {
            visible: root.description !== ""
            text: root.description
            color: root.enabled ? Theme.textMuted : Theme.textDisabled
            font.pointSize: Theme.fontCaption
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            Layout.rightMargin: root.indicator.width + root.spacing
        }
    }
}
