import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Macros (PRD SSH, ABA-07): repetir, editar, dar atalho e apagar o que foi
// gravado do teclado.
ZDialog {
    id: root
    objectName: "macrosDialog"
    readonly property SshController ssh: AppController.ssh
    property bool editing: false
    property string previousName: ""
    property bool canPlay: false
    signal playRequested(string text)

    readonly property var shortcuts: {
        var out = [qsTr("Sem atalho")]
        for (var i = 1; i <= 9; ++i)
            out.push("Ctrl+Alt+" + i)
        return out
    }

    function edit(name, text, shortcut) {
        previousName = name
        nameField.text = name
        content.text = text
        shortcutBox.currentIndex = Math.max(0, shortcuts.indexOf(shortcut))
        problem.text = ""
        editing = true
        open()
        nameField.field.forceActiveFocus()
    }
    onClosed: editing = false

    width: Math.min(560, parent ? parent.width - 2 * Theme.space4 : 560)
    title: !editing ? qsTr("Macros") : previousName !== "" ? qsTr("Editar macro") : qsTr("Guardar macro")
    iconName: "record"

    ColumnLayout {
        width: parent ? parent.width : 500
        spacing: Theme.space3

        ColumnLayout {
            visible: !root.editing
            spacing: Theme.space1
            Layout.fillWidth: true
            Repeater {
                model: root.ssh.macros
                ZListRow {
                    id: row
                    required property var modelData
                    title: modelData.name
                    subtitle: modelData.shortcut
                    iconName: "keyboard"
                    Layout.fillWidth: true
                    onClicked: if (root.canPlay) { root.close(); root.playRequested(modelData.text) }
                    trailing: [
                        ZIconButton {
                            iconName: "play"
                            enabled: root.canPlay
                            label: qsTr("Repetir %1").arg(row.modelData.name)
                            onClicked: { root.close(); root.playRequested(row.modelData.text) }
                        },
                        ZIconButton {
                            iconName: "edit"
                            label: qsTr("Editar %1").arg(row.modelData.name)
                            onClicked: root.edit(row.modelData.name, row.modelData.text, row.modelData.shortcut)
                        },
                        ZIconButton {
                            iconName: "trash"
                            label: qsTr("Apagar %1").arg(row.modelData.name)
                            onClicked: root.ssh.removeMacro(row.modelData.name)
                        }
                    ]
                }
            }
            ZText {
                visible: root.ssh.macros.length === 0
                text: qsTr("Nenhuma macro ainda. No menu do terminal, escolha \"Gravar macro\", digite e pare a gravação.")
                muted: true
                Layout.fillWidth: true
            }
        }

        ColumnLayout {
            visible: root.editing
            spacing: Theme.space3
            Layout.fillWidth: true
            ZTextField { id: nameField; objectName: "macroName"; label: qsTr("Nome"); Layout.fillWidth: true }
            ZText { text: qsTr("O que ela digita"); font.weight: Font.Medium; Layout.fillWidth: true }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: 140
                TextArea {
                    id: content
                    objectName: "macroText"
                    textFormat: TextEdit.PlainText
                    color: Theme.text
                    font.family: Theme.fontMono
                    font.pointSize: Theme.fontBody
                    wrapMode: TextEdit.Wrap
                    selectByMouse: true
                    Accessible.name: qsTr("O que ela digita")
                    background: Rectangle {
                        radius: Theme.radius
                        color: Theme.surface
                        border.width: content.activeFocus ? 2 : 1
                        border.color: content.activeFocus ? Theme.focus : Theme.borderStrong
                    }
                }
            }
            ZText {
                text: qsTr("Teclas especiais aparecem entre <>: <Enter>, <Tab>, <Ctrl+C>.")
                role: "caption"
                muted: true
                Layout.fillWidth: true
            }
            ZComboBox {
                id: shortcutBox
                label: qsTr("Atalho")
                model: root.shortcuts
                Layout.fillWidth: true
            }
            ZBanner {
                tone: "warning"
                text: qsTr("A macro fica em texto claro no disco. Confira se não há senha nem dado sigiloso no texto acima.")
                Layout.fillWidth: true
            }
            ZBanner { id: problem; visible: text !== ""; tone: "danger"; Layout.fillWidth: true }
        }
    }

    footer: ZDialogFooter {
        ZButton { text: root.editing ? qsTr("Descartar") : qsTr("Fechar"); onClicked: root.close() }
        ZButton {
            objectName: "macroSave"
            visible: root.editing
            text: qsTr("Salvar macro")
            kind: "primary"
            onClicked: {
                problem.text = root.ssh.saveMacro(root.previousName, {
                    name: nameField.text, text: content.text,
                    shortcut: shortcutBox.currentIndex > 0 ? root.shortcuts[shortcutBox.currentIndex] : "" })
                if (problem.text === "")
                    root.close()
            }
        }
    }
}
