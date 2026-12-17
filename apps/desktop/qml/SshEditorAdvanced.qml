import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Editor SSH > Avançado: idioma e variáveis enviados ao servidor (SSH-14).
ColumnLayout {
    id: root
    readonly property var opts: AppController.ssh.options
    spacing: Theme.space4
    ZCard {
        title: qsTr("Ambiente")
        Layout.fillWidth: true
        SshCheck {
            key: "sendLocale"
            text: qsTr("Usar no servidor o idioma deste computador")
            description: qsTr("Envia LANG e LC_*. O servidor pode ignorar.")
            mobaName: "Adapt locales on remote server"
            Layout.fillWidth: true
        }
        ColumnLayout {
            objectName: "ssh_environment"
            spacing: Theme.space1
            Layout.fillWidth: true
            ZText { text: qsTr("Variáveis de ambiente"); font.weight: Font.Medium }
            TextArea {
                id: environment
                textFormat: TextEdit.PlainText
                placeholderText: "EDITOR=vim"
                placeholderTextColor: Theme.textMuted
                color: Theme.text
                font.family: Theme.fontMono
                font.pointSize: Theme.fontBody
                selectByMouse: true
                Accessible.name: qsTr("Variáveis de ambiente")
                Layout.fillWidth: true
                Layout.minimumHeight: 90
                // Enquanto a pessoa digita, o texto é dela: linhas vazias ficam.
                function load() { if (!activeFocus) text = root.opts.environment.join("\n") }
                Component.onCompleted: load()
                onActiveFocusChanged: if (!activeFocus) root.opts.environment = text.split("\n").filter(function(l) { return l.trim() !== "" })
                Connections { target: AppController.ssh; function onEditingChanged() { environment.load() } }
                Connections { target: AppController.ssh.options; function onValueChanged(key) { if (key === "environment") environment.load() } }
                background: Rectangle {
                    radius: Theme.radius
                    color: Theme.surface
                    border.width: environment.activeFocus ? 2 : 1
                    border.color: environment.activeFocus ? Theme.focus : Theme.borderStrong
                }
            }
            ZText {
                text: qsTr("Uma por linha, NOME=valor. Ficam em texto claro no disco, e o servidor só aceita as que a configuração dele permitir.")
                role: "caption"
                muted: true
                Layout.fillWidth: true
            }
        }
    }
}
