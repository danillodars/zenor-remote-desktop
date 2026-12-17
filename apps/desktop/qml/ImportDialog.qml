import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Zenor

// Importar conexões (PRD SSH, LST-05, LST-06): de onde vêm, o que entra, o
// que entra em parte e o que não entra, com o motivo, antes de gravar.
ZDialog {
    id: root
    objectName: "importDialog"
    readonly property SshController ssh: AppController.ssh
    property var items: []
    property var rows: []          // escolhidas
    property bool preview: false
    signal imported(int count)

    function start() {
        preview = false
        problem.text = ""
        open()
    }
    function show(result) {
        problem.text = result.error || ""
        if (problem.text !== "")
            return
        items = result.items
        var chosen = []
        for (var i = 0; i < items.length; ++i)
            if (items[i].kind !== "unsupported" && !items[i].exists)
                chosen.push(i)
        rows = chosen
        preview = true
    }

    width: Math.min(680, parent ? parent.width - 2 * Theme.space4 : 680)
    height: preview ? Math.min(600, parent ? parent.height - 2 * Theme.space4 : 600) : implicitHeight
    title: preview ? qsTr("O que vai entrar") : qsTr("Importar conexões")
    subtitle: preview ? qsTr("Nada foi gravado ainda. Senhas não são importadas: o Zenor pede na primeira conexão.") : ""
    iconName: "download"

    ColumnLayout {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: root.preview ? parent.height : implicitHeight
        spacing: Theme.space2
        ZBanner { id: problem; objectName: "importProblem"; visible: text !== ""; tone: "danger"; Layout.fillWidth: true }
        ZListRow {
            visible: !root.preview
            objectName: "importMoba"
            iconName: "file"
            title: qsTr("Arquivo do MobaXterm")
            subtitle: qsTr("MobaXterm.ini, ou um .mxtsessions exportado por ele")
            Layout.fillWidth: true
            onClicked: fileDialog.open()
        }
        ZListRow {
            visible: !root.preview
            objectName: "importOpenSsh"
            iconName: "terminal"
            title: qsTr("Apelidos do OpenSSH")
            subtitle: "~/.ssh/config"
            Layout.fillWidth: true
            onClicked: root.show(root.ssh.previewSystem("openssh"))
        }
        ZListRow {
            visible: !root.preview
            iconName: "server"
            title: qsTr("Sessões do PuTTY deste computador")
            subtitle: "~/.putty/sessions"
            Layout.fillWidth: true
            onClicked: root.show(root.ssh.previewSystem("putty"))
        }
        ZListRow {
            visible: !root.preview
            iconName: "file"
            title: qsTr("Arquivo exportado pelo Zenor ou pelo PuTTY")
            subtitle: qsTr("Conexões do Zenor (.zenor-ssh) ou registro do Windows (.reg)")
            Layout.fillWidth: true
            onClicked: fileDialog.open()
        }

        ListView {
            objectName: "importList"
            visible: root.preview
            model: root.items
            clip: true
            spacing: 2
            ScrollBar.vertical: ScrollBar {}
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Conexões encontradas")
            Layout.fillWidth: true
            Layout.fillHeight: true
            delegate: ZCheckBox {
                required property var modelData
                required property int index
                width: ListView.view.width - Theme.space3
                enabled: modelData.kind !== "unsupported"
                text: (modelData.group !== "" ? modelData.group.replace(/\//g, " › ") + " › " : "") + modelData.name
                description: [modelData.kind === "ssh" ? "SSH" : modelData.kind === "rdp" ? "RDP" : qsTr("Não entra"),
                              modelData.address, modelData.exists ? qsTr("Já existe: entra com outro nome") : ""]
                             .concat(modelData.notes).filter(function(t) { return t !== "" }).join(" · ")
                checked: root.rows.indexOf(index) >= 0
                onToggled: {
                    var on = checked
                    checked = Qt.binding(function() { return root.rows.indexOf(index) >= 0 })
                    var list = root.rows.filter(function(r) { return r !== index })
                    if (on)
                        list.push(index)
                    root.rows = list
                }
            }
            ZText {
                anchors.centerIn: parent
                visible: root.items.length === 0
                text: qsTr("Nenhuma conexão encontrada.")
                muted: true
            }
        }
    }

    footer: ZDialogFooter {
        ZButton {
            text: root.preview ? qsTr("Voltar") : qsTr("Cancelar")
            onClicked: if (root.preview) root.preview = false; else root.close()
        }
        ZButton {
            objectName: "importConfirm"
            visible: root.preview
            enabled: root.rows.length > 0
            text: qsTr("Importar %1").arg(root.rows.length)
            kind: "primary"
            onClicked: {
                var n = root.ssh.importSelected(root.rows)
                root.close()
                root.imported(n)
            }
        }
    }

    FileDialog {
        id: fileDialog
        title: qsTr("Importar conexões")
        nameFilters: [qsTr("Conexões (*.mxtsessions *.ini *.reg *.zenor-ssh *.conf)"), qsTr("Todos os arquivos (*)")]
        onAccepted: root.show(root.ssh.previewImport(selectedFile))
    }
}
