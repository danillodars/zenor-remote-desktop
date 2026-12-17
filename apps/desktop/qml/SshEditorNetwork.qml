import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Editor SSH > Segurança e rede: servidores de salto, proxy, agente,
// conexão viva e equipamentos antigos.
ColumnLayout {
    id: root
    readonly property SshController ssh: AppController.ssh
    readonly property var opts: ssh.options
    spacing: Theme.space4

    ZCard {
        objectName: "ssh_jumps"
        title: qsTr("Servidores de salto")
        subtitle: qsTr("Quando o destino só é alcançado passando por outro servidor. A ordem é a do caminho.")
        Layout.fillWidth: true
        Repeater {
            model: root.opts.jumps
            RowLayout {
                id: jump
                required property string modelData
                required property int index
                spacing: Theme.space2
                Layout.fillWidth: true
                ZText { text: (index + 1) + ". " + modelData; Layout.fillWidth: true }
                ZIconButton {
                    iconName: "close"
                    label: qsTr("Retirar %1").arg(jump.modelData)
                    onClicked: {
                        var list = Array.from(root.opts.jumps)
                        list.splice(jump.index, 1)
                        root.opts.jumps = list
                    }
                }
            }
        }
        RowLayout {
            spacing: Theme.space2
            Layout.fillWidth: true
            ComboBox {
                id: jumpBox
                objectName: "ssh_jumpBox"
                editable: true
                model: root.ssh.connections.map(function(c) { return c.name }).filter(function(n) {
                    return n !== root.ssh.editing && root.opts.jumps.indexOf(n) < 0 })
                currentIndex: -1
                implicitHeight: Theme.controlHeight
                Accessible.name: qsTr("Servidor de salto")
                Layout.fillWidth: true
                onAccepted: root.addJump()
            }
            ZButton { text: qsTr("Acrescentar"); iconName: "plus"; onClicked: root.addJump() }
        }
        ZText {
            text: qsTr("Escolha uma conexão salva ou digite usuario@servidor:porta.")
            role: "caption"
            muted: true
            Layout.fillWidth: true
        }
    }
    function addJump() {
        var text = jumpBox.editText.trim()
        if (text === "" || opts.jumps.indexOf(text) >= 0)
            return
        opts.jumps = Array.from(opts.jumps).concat([text])
        jumpBox.editText = ""
    }

    ZCard {
        title: qsTr("Proxy")
        Layout.fillWidth: true
        ZComboBox {
            objectName: "ssh_proxyKind"
            label: qsTr("Conectar por um proxy")
            model: [qsTr("Não"), "SOCKS5", "HTTP"]
            currentIndex: root.opts.proxyKind
            onActivated: function(index) { root.opts.proxyKind = index }
            Layout.fillWidth: true
        }
        RowLayout {
            visible: root.opts.proxyKind !== 0
            spacing: Theme.space3
            Layout.fillWidth: true
            SshText { key: "proxyHost"; label: qsTr("Endereço do proxy"); Layout.fillWidth: true }
            ZTextField {
                objectName: "ssh_proxyPort"
                label: qsTr("Porta")
                text: root.opts.proxyPort
                field.validator: IntValidator { bottom: 1; top: 65535 }
                onTextEdited: if (field.acceptableInput) root.opts.proxyPort = parseInt(text)
                Layout.preferredWidth: 110
            }
        }
    }

    ZCard {
        title: qsTr("Conexão")
        Layout.fillWidth: true
        ZComboBox {
            objectName: "ssh_keepAliveSeconds"
            label: qsTr("Manter a conexão viva")
            helpText: qsTr("Evita que firewalls derrubem uma sessão parada e descobre logo uma queda.")
            readonly property var values: [60, 15, 30, 120, 300, 0]
            model: [qsTr("A cada 60 segundos (recomendado)"), qsTr("A cada 15 segundos"), qsTr("A cada 30 segundos"),
                    qsTr("A cada 2 minutos"), qsTr("A cada 5 minutos"), qsTr("Desligado")]
            currentIndex: Math.max(0, values.indexOf(root.opts.keepAliveSeconds))
            onActivated: function(index) { root.opts.keepAliveSeconds = values[index] }
            Layout.fillWidth: true
        }
        SshCheck {
            key: "compression"
            text: qsTr("Comprimir os dados")
            description: qsTr("Ajuda em redes lentas; em redes rápidas, atrapalha.")
            mobaName: "Compression"
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Segurança")
        Layout.fillWidth: true
        SshCheck {
            key: "useAgent"
            text: qsTr("Usar o agente de chaves do sistema")
            description: qsTr("As chaves já desbloqueadas nesta sessão do Linux entram sem pedir a frase.")
            Layout.fillWidth: true
        }
        SshCheck {
            key: "agentForwarding"
            text: qsTr("Encaminhar o agente ao servidor (não recomendado)")
            description: qsTr("Quem administra o servidor poderia usar as suas chaves enquanto você estiver conectado. Prefira um servidor de salto.")
            mobaName: "Allow agent forwarding"
            Layout.fillWidth: true
        }
        SshCheck {
            key: "legacyAlgorithms"
            text: qsTr("Aceitar algoritmos antigos (não recomendado)")
            description: qsTr("Só para equipamentos de rede que não aceitam os atuais. A aba mostra um aviso enquanto estiver ligado.")
            Layout.fillWidth: true
        }
    }
}
