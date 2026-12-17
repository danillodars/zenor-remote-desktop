import QtQuick
import QtQuick.Controls
import Zenor

// Caixa de marcar ligada a uma opção da conexão SSH em edição. 'mobaName'
// é o nome da opção no MobaXterm (dica).
ZCheckBox {
    id: root
    required property string key
    property string mobaName: ""
    readonly property var opts: AppController.ssh.options
    objectName: "ssh_" + key
    checked: opts[key] === true
    onToggled: {
        var wanted = checked
        checked = Qt.binding(function() { return opts[key] === true })
        opts[key] = wanted
    }
    ToolTip.text: mobaName !== "" ? qsTr("No MobaXterm: %1").arg(mobaName) : ""
    ToolTip.visible: hovered && mobaName !== ""
}
