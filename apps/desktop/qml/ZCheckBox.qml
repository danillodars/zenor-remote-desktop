import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Caixa de marcar com título e uma linha que explica o efeito (EDI-02). O
// nome da opção no MSTSC vai para a dica.
CheckBox {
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
        implicitWidth: 20
        implicitHeight: 20
        x: root.leftPadding
        y: root.topPadding + 2
        radius: 4
        color: root.checked ? (root.enabled ? Theme.accent : Theme.textDisabled) : Theme.surface
        border.width: root.checked ? 0 : 1.5
        border.color: root.enabled ? Theme.borderStrong : Theme.textDisabled
        ZIcon {
            anchors.centerIn: parent
            visible: root.checked
            name: "check"
            size: 16
            color: Theme.textOnAccent
        }
        Rectangle {
            anchors.fill: parent
            anchors.margins: -3
            radius: 6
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
            Layout.leftMargin: root.indicator.width + root.spacing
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
            Layout.leftMargin: root.indicator.width + root.spacing
        }
    }
}
