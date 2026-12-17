import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Campo com rótulo, ajuda e erro (PRD do redesenho, VIS-02, EDI-07).
ColumnLayout {
    id: root
    property string label: ""
    property string helpText: ""
    property string errorText: ""
    property alias text: field.text
    property alias placeholderText: field.placeholderText
    property alias echoMode: field.echoMode
    property alias field: field
    property alias readOnly: field.readOnly
    property string optionKey: ""   // opção editada (teste de cobertura do editor)
    property string mstscName: ""   // nome da opção no MSTSC (dica e busca)
    signal accepted()
    signal editingFinished()
    signal textEdited()
    signal keyPressed(var event)   // antes do campo tratar a tecla

    spacing: Theme.space1

    ZText {
        visible: root.label !== ""
        text: root.label
        font.weight: Font.Medium
        Layout.fillWidth: true
    }
    TextField {
        id: field
        Layout.fillWidth: true
        implicitHeight: Math.max(Theme.controlHeight, contentHeight + topPadding + bottomPadding)
        leftPadding: Theme.space3
        rightPadding: Theme.space3
        color: Theme.text
        placeholderTextColor: Theme.textMuted
        selectionColor: Theme.accent
        selectedTextColor: Theme.textOnAccent
        font.pointSize: Theme.fontBody
        selectByMouse: true
        Accessible.name: root.label !== "" ? root.label : placeholderText
        Accessible.description: root.errorText !== "" ? root.errorText : root.helpText
        onAccepted: root.accepted()
        onEditingFinished: root.editingFinished()
        onTextEdited: root.textEdited()
        Keys.onPressed: function(event) { root.keyPressed(event) }
        ToolTip.text: root.mstscName !== "" ? qsTr("No Windows: %1").arg(root.mstscName) : ""
        ToolTip.visible: hovered && root.mstscName !== ""
        ToolTip.delay: 800
        background: Rectangle {
            radius: Theme.radius
            color: field.enabled ? Theme.surface : Theme.surfaceAlt
            border.width: field.activeFocus ? 2 : 1
            border.color: root.errorText !== "" ? Theme.danger
                        : field.activeFocus ? Theme.focus : Theme.borderStrong
        }
    }
    RowLayout {
        visible: root.errorText !== ""
        spacing: Theme.space1
        Layout.fillWidth: true
        ZIcon { name: "alert"; color: Theme.danger; size: Theme.iconSmall; Layout.alignment: Qt.AlignTop }
        ZText {
            text: root.errorText
            color: Theme.danger
            role: "caption"
            Layout.fillWidth: true
        }
    }
    ZText {
        visible: root.helpText !== "" && root.errorText === ""
        text: root.helpText
        role: "caption"
        muted: true
        Layout.fillWidth: true
    }
}
