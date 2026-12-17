import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Túneis e portas do servidor (PRD SSH, TUN-02, TUN-04, TUN-09): os túneis
// abertos nesta sessão e as portas em que o servidor atende.
FocusScope {
    id: root
    objectName: "tunnelsPanel"
    required property TerminalSession session
    signal manageRequested()

    ScrollView {
        id: scroll
        anchors.fill: parent
        anchors.margins: Theme.space2
        contentWidth: availableWidth
        clip: true
        ColumnLayout {
            width: scroll.availableWidth
            spacing: Theme.space2

            RowLayout {
                Layout.fillWidth: true
                ZText { text: qsTr("Túneis desta sessão"); role: "emphasis"; Layout.fillWidth: true }
                ZButton {
                    text: qsTr("Gerenciar")
                    kind: "subtle"
                    onClicked: root.manageRequested()
                }
            }
            ZText {
                visible: root.session.tunnels.length === 0
                text: qsTr("Nenhum túnel aberto. Use as portas abaixo, ou \"Gerenciar\" para guardar um túnel.")
                muted: true
                Layout.fillWidth: true
            }
            Repeater {
                model: root.session.tunnels
                ZCard {
                    id: tunnel
                    required property var modelData
                    padding: Theme.space2
                    spacing: Theme.space1
                    Layout.fillWidth: true
                    RowLayout {
                        spacing: Theme.space2
                        Layout.fillWidth: true
                        ZIcon {
                            name: tunnel.modelData.error !== "" ? "alert" : "tunnel"
                            size: Theme.iconSmall + 2
                            color: tunnel.modelData.error !== "" ? Theme.danger
                                 : tunnel.modelData.active ? Theme.success : Theme.textMuted
                        }
                        ZText {
                            text: tunnel.modelData.name
                            font.weight: Font.Medium
                            elide: Text.ElideRight
                            wrapMode: Text.NoWrap
                            Layout.fillWidth: true
                        }
                        ZIconButton {
                            iconName: "close"
                            label: qsTr("Parar o túnel %1").arg(tunnel.modelData.name)
                            onClicked: root.session.stopTunnel(tunnel.modelData.id)
                        }
                    }
                    ZText { text: tunnel.modelData.path; role: "caption"; muted: true; Layout.fillWidth: true }
                    ZText {
                        text: tunnel.modelData.error !== "" ? tunnel.modelData.error
                            : !tunnel.modelData.active ? qsTr("Abrindo...")
                            : qsTr("%1 conexões · %2").arg(tunnel.modelData.connections).arg(tunnel.modelData.traffic)
                        role: "caption"
                        color: tunnel.modelData.error !== "" ? Theme.danger : Theme.textMuted
                        Layout.fillWidth: true
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: Theme.space3
                ZText { text: qsTr("Portas do servidor"); role: "emphasis"; Layout.fillWidth: true }
                ZButton {
                    objectName: "refreshPortsButton"
                    text: root.session.portsLoading ? qsTr("Procurando...") : qsTr("Procurar")
                    kind: "subtle"
                    enabled: root.session.active && !root.session.portsLoading
                    onClicked: root.session.refreshPorts()
                }
            }
            ZText {
                text: root.session.portsMessage !== "" ? root.session.portsMessage
                    : qsTr("Programas que atendem no servidor. Abra um deles neste computador com um clique, sem decorar endereços.")
                muted: true
                Layout.fillWidth: true
            }
            Repeater {
                model: root.session.ports
                RowLayout {
                    id: port
                    required property var modelData
                    required property int index
                    spacing: Theme.space1
                    Layout.fillWidth: true
                    ColumnLayout {
                        spacing: 0
                        Layout.fillWidth: true
                        ZText {
                            text: port.modelData.program !== "" ? qsTr("%1 · %2").arg(port.modelData.port).arg(port.modelData.program)
                                                                : String(port.modelData.port)
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            wrapMode: Text.NoWrap
                            Layout.fillWidth: true
                        }
                        ZText {
                            text: port.modelData.onlyLocal ? qsTr("Só dentro do servidor") : port.modelData.address
                            role: "caption"
                            muted: true
                            Layout.fillWidth: true
                        }
                    }
                    ZButton {
                        text: qsTr("Abrir no navegador")
                        kind: "subtle"
                        onClicked: root.session.openPortInBrowser(port.index)
                    }
                    ZIconButton {
                        iconName: "tunnel"
                        label: qsTr("Criar túnel para a porta %1").arg(port.modelData.port)
                        onClicked: root.session.createPortTunnel(port.index)
                    }
                }
            }
        }
    }
}
