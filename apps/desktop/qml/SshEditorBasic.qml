import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Editor SSH > Básico: só o endereço é obrigatório (LST-03).
ColumnLayout {
    id: root
    readonly property SshController ssh: AppController.ssh
    readonly property var opts: ssh.options
    signal saveRequested()
    spacing: Theme.space4

    ZCard {
        title: qsTr("Conexão")
        Layout.fillWidth: true
        SshText {
            key: "name"
            label: qsTr("Nome")
            placeholderText: qsTr("ex.: Banco de dados")
            helpText: qsTr("Como a conexão aparece na lista. Dar um nome guarda a conexão.")
            onEditingFinished: if (text.trim() !== "" && root.ssh.editing === "" && root.opts.host.trim() !== "") root.saveRequested()
            Layout.fillWidth: true
        }
        RowLayout {
            spacing: Theme.space3
            Layout.fillWidth: true
            SshText {
                key: "host"
                label: qsTr("Servidor")
                placeholderText: qsTr("ex.: servidor01 ou 192.168.0.10")
                field.inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhUrlCharactersOnly
                Layout.fillWidth: true
            }
            ZTextField {
                objectName: "ssh_port"
                label: qsTr("Porta")
                text: root.opts.port
                field.validator: IntValidator { bottom: 1; top: 65535 }
                field.inputMethodHints: Qt.ImhDigitsOnly
                onTextEdited: if (field.acceptableInput) root.opts.port = parseInt(text)
                onEditingFinished: text = Qt.binding(function() { return root.opts.port })
                Layout.preferredWidth: 110
                Layout.alignment: Qt.AlignTop
            }
        }
        SshText {
            key: "username"
            label: qsTr("Usuário")
            helpText: qsTr("Vazio: o do ~/.ssh/config, ou o Zenor pergunta ao conectar.")
            Layout.fillWidth: true
        }
        ZComboBox {
            objectName: "ssh_group"
            label: qsTr("Grupo (opcional)")
            helpText: qsTr("Use / para um grupo dentro de outro: Clientes/Norte.")
            model: root.ssh.groups
            box.editable: true
            // Editável: o texto vale mais do que a lista.
            box.contentItem: TextField {
                leftPadding: Theme.space3
                text: root.opts.group
                color: Theme.text
                font.pointSize: Theme.fontBody
                selectByMouse: true
                Accessible.name: qsTr("Grupo")
                background: Item {}
                onTextEdited: root.opts.group = text
            }
            onActivated: function(index) { root.opts.group = root.ssh.groups[index] }
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Entrada")
        subtitle: qsTr("O Zenor tenta as chaves e só então pede a senha. A senha fica no cofre do sistema se você marcar \"Lembrar\".")
        Layout.fillWidth: true
        ZComboBox {
            id: keyBox
            objectName: "ssh_identityFile"
            label: qsTr("Chave")
            readonly property var keys: root.ssh.keys()
            readonly property var files: {
                var out = [""].concat(keys.map(function(k) { return k.file }))
                if (root.opts.identityFile !== "" && out.indexOf(root.opts.identityFile) < 0)
                    out.push(root.opts.identityFile)
                return out
            }
            model: files.map(function(f, i) {
                if (f === "")
                    return qsTr("As chaves deste computador (recomendado)")
                return i <= keys.length ? qsTr("%1 (%2)").arg(keys[i - 1].name).arg(keys[i - 1].type) : f
            })
            currentIndex: Math.max(0, files.indexOf(root.opts.identityFile))
            onActivated: function(index) { root.opts.identityFile = files[index] }
            Layout.fillWidth: true
        }
        SshCheck {
            key: "promptForPassword"
            text: qsTr("Sempre pedir a senha")
            description: qsTr("Não usa a senha guardada no cofre.")
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Identificação")
        Layout.fillWidth: true
        SshCheck {
            key: "production"
            text: qsTr("Servidor de produção")
            description: qsTr("Marca a aba e pede confirmação, com o nome do servidor, antes de colar várias linhas, digitar em vários terminais, executar em grupo e apagar ou substituir arquivos.")
            Layout.fillWidth: true
        }
        ColumnLayout {
            objectName: "ssh_color"
            spacing: Theme.space2
            Layout.fillWidth: true
            ZText { text: qsTr("Cor da aba e da borda"); font.weight: Font.Medium }
            Flow {
                spacing: Theme.space2
                Layout.fillWidth: true
                Repeater {
                    model: Theme.connectionColors
                    AbstractButton {
                        id: swatch
                        required property string modelData
                        required property int index
                        readonly property bool chosen: root.opts.color === modelData
                        implicitWidth: Theme.targetSize
                        implicitHeight: Theme.targetSize
                        focusPolicy: Qt.StrongFocus
                        Accessible.role: Accessible.RadioButton
                        Accessible.name: modelData === "" ? qsTr("Sem cor") : qsTr("Cor %1").arg(index)
                        Accessible.checked: chosen
                        onClicked: root.opts.color = modelData
                        background: Rectangle {
                            radius: Theme.radius
                            color: swatch.modelData === "" ? Theme.surface : swatch.modelData
                            border.width: swatch.visualFocus ? 2 : 1
                            border.color: swatch.visualFocus ? Theme.focus : Theme.borderStrong
                        }
                        contentItem: Item {
                            ZIcon {
                                anchors.centerIn: parent
                                name: swatch.chosen ? "check" : swatch.modelData === "" ? "close" : ""
                                size: Theme.iconSmall
                                color: swatch.modelData === "" ? Theme.textMuted : Theme.surface
                            }
                        }
                    }
                }
            }
        }
    }
}
