import QtQuick
import QtQuick.Layouts
import Zenor

// Editor SSH > Túneis e X11 (TUN-01 a TUN-06).
ColumnLayout {
    id: root
    readonly property SshController ssh: AppController.ssh
    readonly property var opts: ssh.options
    signal manageTunnelsRequested()
    spacing: Theme.space4
    ZCard {
        objectName: "ssh_tunnels"
        title: qsTr("Túneis")
        subtitle: qsTr("Um túnel leva uma porta do servidor até este computador, ou o contrário, por dentro da conexão.")
        Layout.fillWidth: true
        ZButton {
            text: qsTr("Gerenciar túneis")
            iconName: "tunnel"
            onClicked: root.manageTunnelsRequested()
        }
    }
    ZCard {
        title: qsTr("Programas gráficos (X11)")
        Layout.fillWidth: true
        SshCheck {
            key: "x11"
            text: qsTr("Mostrar aqui as janelas de programas do servidor")
            description: qsTr("Um servidor invadido poderia observar e controlar outras janelas deste computador. Ligue só em servidores de confiança.")
            mobaName: "X11-Forwarding"
            Layout.fillWidth: true
        }
        SshCheck {
            key: "x11Trusted"
            visible: root.opts.x11
            text: qsTr("Dar acesso total à tela")
            description: qsTr("Alguns programas só funcionam assim. Tira a proteção que limita o que o servidor pode fazer com a sua tela.")
            Layout.fillWidth: true
            Layout.leftMargin: Theme.space5
        }
    }
}
