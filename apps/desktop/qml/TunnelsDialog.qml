import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Túneis salvos (PRD SSH, TUN-01 a TUN-04): lista com o estado e editor
// que mostra, em uma frase, o caminho que os dados fazem.
ZDialog {
    id: root
    objectName: "tunnelsDialog"
    readonly property SshController ssh: AppController.ssh
    readonly property TunnelManager tunnels: ssh.tunnels
    property int row: -2          // -2 = lista, -1 = túnel novo, n = editando
    readonly property bool editing: row >= -1
    property var draft: ({})

    function set(key, value) {
        var d = Object.assign({}, draft)
        d[key] = value
        draft = d
    }
    function edit(which) {
        var d = which >= 0 ? tunnels.get(which) : {
            name: "", connection: ssh.connections.length > 0 ? ssh.connections[0].name : "", kind: 0,
            bindAddress: "127.0.0.1", listenPort: 8080, targetHost: "localhost", targetPort: 80,
            start: 0, autoReconnect: true }
        draft = d
        nameField.text = d.name
        listenField.text = d.listenPort > 0 ? d.listenPort : ""
        hostField.text = d.targetHost
        portField.text = d.targetPort > 0 ? d.targetPort : ""
        problem.text = ""
        row = which
        nameField.field.forceActiveFocus()
    }
    onClosed: row = -2

    readonly property bool exposed: draft.bindAddress !== undefined && draft.bindAddress !== "127.0.0.1"
                                    && draft.bindAddress !== "localhost" && draft.bindAddress !== "::1"

    width: Math.min(640, parent ? parent.width - 2 * Theme.space4 : 640)
    height: Math.min(implicitHeight, parent ? parent.height - 2 * Theme.space4 : implicitHeight)
    title: row === -1 ? qsTr("Novo túnel") : row >= 0 ? qsTr("Editar túnel") : qsTr("Túneis")
    iconName: "tunnel"

    ScrollView {
        id: scroll
        anchors.fill: parent
        implicitHeight: body.implicitHeight
        contentWidth: availableWidth
        clip: true
        ColumnLayout {
            id: body
            width: scroll.availableWidth
            spacing: Theme.space3

            // Lista.
            Repeater {
                model: root.tunnels
                ZListRow {
                    id: entry
                    required property int index
                    required property string name
                    required property string connection
                    required property string path
                    required property string state
                    required property string detail
                    required property bool exposed
                    readonly property bool running: state !== "stopped" && state !== "failed"
                    visible: !root.editing
                    iconName: state === "failed" ? "alert" : "tunnel"
                    iconColor: state === "failed" ? Theme.danger : state === "active" ? Theme.success : Theme.textMuted
                    title: name
                    subtitle: path
                    Layout.fillWidth: true
                    meta: state === "active" ? qsTr("ativo") : state === "connecting" ? qsTr("conectando")
                        : state === "waiting" ? qsTr("esperando") : state === "failed" ? qsTr("falhou") : qsTr("parado")
                    ToolTip.text: detail !== "" ? detail : path
                    ToolTip.visible: hovered
                    ToolTip.delay: 500
                    onClicked: root.edit(index)
                    trailing: [
                        ZIcon { visible: entry.exposed; name: "alert"; size: Theme.iconSmall; color: Theme.warning },
                        ZIconButton {
                            iconName: entry.running ? "power" : "play"
                            iconColor: entry.running ? Theme.danger : Theme.accent
                            label: entry.running ? qsTr("Parar %1").arg(entry.name) : qsTr("Iniciar %1").arg(entry.name)
                            onClicked: entry.running ? root.tunnels.stop(entry.index) : root.tunnels.start(entry.index)
                        },
                        ZIconButton {
                            iconName: "trash"
                            label: qsTr("Apagar %1").arg(entry.name)
                            onClicked: root.tunnels.remove(entry.index)
                        }
                    ]
                }
            }
            ZText {
                visible: !root.editing && root.tunnels.count === 0
                text: root.ssh.connections.length === 0
                      ? qsTr("Um túnel passa por uma conexão SSH salva. Guarde uma conexão primeiro.")
                      : qsTr("Nenhum túnel ainda. Um túnel abre, neste computador, uma porta que leva a um serviço do lado do servidor.")
                muted: true
                Layout.fillWidth: true
            }

            // Editor.
            ColumnLayout {
                visible: root.editing
                spacing: Theme.space3
                Layout.fillWidth: true
                ZTextField {
                    id: nameField
                    objectName: "tunnelName"
                    label: qsTr("Nome")
                    placeholderText: qsTr("ex.: Banco de dados")
                    onTextEdited: root.set("name", text)
                    Layout.fillWidth: true
                }
                ZComboBox {
                    label: qsTr("Pela conexão")
                    readonly property var names: root.ssh.connections.map(function(c) { return c.name })
                    model: names
                    currentIndex: names.indexOf(root.draft.connection)
                    onActivated: function(index) { root.set("connection", names[index]) }
                    Layout.fillWidth: true
                }
                ColumnLayout {
                    spacing: 0
                    Layout.fillWidth: true
                    Repeater {
                        model: [
                            { t: qsTr("Trazer um serviço do servidor até aqui"), d: qsTr("Uma porta deste computador leva a um endereço alcançado pelo servidor."), m: "Local port forwarding" },
                            { t: qsTr("Levar um serviço daqui até o servidor"), d: qsTr("Uma porta do servidor leva a um endereço alcançado por este computador."), m: "Remote port forwarding" },
                            { t: qsTr("Navegar como se estivesse no servidor"), d: qsTr("Abre um proxy SOCKS neste computador, que sai pelo servidor."), m: "Dynamic port forwarding (SOCKS proxy)" }
                        ]
                        ZRadio {
                            required property var modelData
                            required property int index
                            text: modelData.t
                            description: modelData.d
                            checked: root.draft.kind === index
                            onToggled: { checked = Qt.binding(function() { return root.draft.kind === index }); root.set("kind", index) }
                            ToolTip.text: qsTr("No MobaXterm: %1").arg(modelData.m)
                            ToolTip.visible: hovered
                            Layout.fillWidth: true
                        }
                    }
                }
                RowLayout {
                    spacing: Theme.space3
                    Layout.fillWidth: true
                    ZTextField {
                        id: listenField
                        objectName: "tunnelListenPort"
                        label: root.draft.kind === 1 ? qsTr("Porta no servidor") : qsTr("Porta neste computador")
                        field.validator: IntValidator { bottom: 1; top: 65535 }
                        onTextEdited: root.set("listenPort", parseInt(text) || 0)
                        Layout.preferredWidth: 180
                        Layout.alignment: Qt.AlignTop
                    }
                    ZTextField {
                        id: hostField
                        objectName: "tunnelTargetHost"
                        visible: root.draft.kind !== 2
                        label: qsTr("Endereço de destino")
                        helpText: root.draft.kind === 1 ? qsTr("Visto deste computador.") : qsTr("Visto do servidor: localhost é o próprio servidor.")
                        onTextEdited: root.set("targetHost", text)
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignTop
                    }
                    ZTextField {
                        id: portField
                        objectName: "tunnelTargetPort"
                        visible: root.draft.kind !== 2
                        label: qsTr("Porta")
                        field.validator: IntValidator { bottom: 1; top: 65535 }
                        onTextEdited: root.set("targetPort", parseInt(text) || 0)
                        Layout.preferredWidth: 100
                        Layout.alignment: Qt.AlignTop
                    }
                }
                ZCard {
                    visible: pathText.text !== ""
                    padding: Theme.space3
                    color: Theme.surfaceAlt
                    Layout.fillWidth: true
                    ZText { text: qsTr("Caminho"); role: "caption"; muted: true; Layout.fillWidth: true }
                    ZText { id: pathText; objectName: "tunnelPath"; text: root.editing ? root.tunnels.describe(root.draft) : ""; Layout.fillWidth: true }
                }
                ZCheckBox {
                    objectName: "tunnelExposed"
                    text: root.draft.kind === 1 ? qsTr("Aceitar conexões de outros computadores no servidor")
                                                : qsTr("Aceitar conexões de outros computadores da rede")
                    checked: root.exposed
                    onToggled: { var on = checked; checked = Qt.binding(function() { return root.exposed }); root.set("bindAddress", on ? "0.0.0.0" : "127.0.0.1") }
                    Layout.fillWidth: true
                }
                ZBanner {
                    visible: root.exposed
                    tone: "warning"
                    text: qsTr("Qualquer computador que alcance esta porta usará o túnel, sem senha. Deixe desmarcado se só você precisa dele.")
                    Layout.fillWidth: true
                }
                ZComboBox {
                    label: qsTr("Quando iniciar")
                    model: [qsTr("Só quando eu mandar"), qsTr("Ao abrir o Zenor"), qsTr("Junto com a sessão desta conexão")]
                    currentIndex: root.draft.start || 0
                    onActivated: function(index) { root.set("start", index) }
                    Layout.fillWidth: true
                }
                ZCheckBox {
                    text: qsTr("Religar sozinho se a conexão cair")
                    checked: root.draft.autoReconnect === true
                    onToggled: { var on = checked; checked = Qt.binding(function() { return root.draft.autoReconnect === true }); root.set("autoReconnect", on) }
                    Layout.fillWidth: true
                }
                ZBanner { id: problem; visible: text !== ""; tone: "danger"; Layout.fillWidth: true }
            }
        }
    }

    footer: ZDialogFooter {
        leading: ZButton {
            objectName: "newTunnelButton"
            visible: !root.editing
            enabled: root.ssh.connections.length > 0
            text: qsTr("Novo túnel")
            iconName: "plus"
            onClicked: root.edit(-1)
        }
        ZButton {
            text: root.editing ? qsTr("Voltar") : qsTr("Fechar")
            onClicked: if (root.editing) root.row = -2; else root.close()
        }
        ZButton {
            objectName: "saveTunnelButton"
            visible: root.editing
            text: qsTr("Salvar túnel")
            kind: "primary"
            onClicked: {
                problem.text = root.tunnels.save(root.row, root.draft)
                if (problem.text === "")
                    root.row = -2
            }
        }
    }
}
