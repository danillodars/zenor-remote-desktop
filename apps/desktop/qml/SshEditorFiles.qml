import QtQuick
import QtQuick.Layouts
import Zenor

// Editor SSH > Arquivos.
ColumnLayout {
    id: root
    readonly property var opts: AppController.ssh.options
    spacing: Theme.space4
    ZCard {
        title: qsTr("Arquivos do servidor")
        Layout.fillWidth: true
        SshCheck {
            key: "filesPanel"
            text: qsTr("Abrir o painel de arquivos ao conectar")
            description: qsTr("Usa a mesma conexão do terminal, sem pedir a senha de novo.")
            mobaName: "SSH-browser"
            enabled: !root.opts.filesOnly
            Layout.fillWidth: true
        }
        SshCheck {
            key: "filesOnly"
            text: qsTr("Só arquivos, sem terminal")
            description: qsTr("Para contas que só podem transferir arquivos (SFTP).")
            mobaName: "SFTP session"
            Layout.fillWidth: true
        }
    }
}
