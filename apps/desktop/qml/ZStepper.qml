import QtQuick
import QtQuick.Layouts
import Zenor

// Etapas de um processo (SES-01): as anteriores com "✓", a atual em
// destaque, as próximas apagadas. 'darkBackground' para o fundo da sessão.
ColumnLayout {
    id: root
    property var steps: []
    property int current: 0
    property bool darkBackground: false

    spacing: Theme.space2
    Accessible.role: Accessible.List

    Repeater {
        model: root.steps
        RowLayout {
            id: step
            required property int index
            required property string modelData
            readonly property bool done: index < root.current
            readonly property bool active: index === root.current
            spacing: Theme.space3
            Accessible.role: Accessible.ListItem
            Accessible.name: modelData + (done ? " — " + qsTr("concluída") : active ? " — " + qsTr("em andamento") : "")
            Rectangle {
                implicitWidth: 24
                implicitHeight: 24
                radius: 12
                color: step.done || step.active ? Theme.accent : "transparent"
                border.width: step.done || step.active ? 0 : 1.5
                border.color: root.darkBackground ? Theme.sessionTextMuted : Theme.borderStrong
                ZIcon {
                    anchors.centerIn: parent
                    visible: step.done
                    name: "check"
                    size: 16
                    color: Theme.textOnAccent
                }
                ZText {
                    anchors.centerIn: parent
                    visible: !step.done
                    text: String(step.index + 1)
                    role: "caption"
                    color: step.active ? Theme.textOnAccent : (root.darkBackground ? Theme.sessionTextMuted : Theme.textMuted)
                }
            }
            ZText {
                text: step.modelData
                font.weight: step.active ? Font.DemiBold : Font.Normal
                color: root.darkBackground ? (step.active || step.done ? Theme.sessionText : Theme.sessionTextMuted)
                                   : (step.active || step.done ? Theme.text : Theme.textMuted)
                Layout.fillWidth: true
            }
        }
    }
}
