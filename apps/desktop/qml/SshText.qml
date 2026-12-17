import QtQuick
import Zenor

// Campo de uma opção da conexão SSH em edição (SshController.options).
ZTextField {
    id: root
    required property string key
    readonly property var opts: AppController.ssh.options
    objectName: "ssh_" + key
    text: opts[key]
    onTextEdited: if (text !== opts[key]) opts[key] = text
}
