import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Executar em um grupo (PRD SSH, ABA-10): escolher os servidores, confirmar
// a lista e acompanhar o resultado de cada um.
ZDialog {
    id: root
    objectName: "groupRunDialog"
    readonly property SshController ssh: AppController.ssh
    readonly property GroupRunner runner: ssh.runner
    property string group: ""
    property var chosen: []              // nomes
    property string stage: "choose"      // choose | confirm | results
    property int openRow: -1
    readonly property var available: ssh.connections
    readonly property var production: available.filter(function(c) { return c.production && chosen.indexOf(c.name) >= 0 })
                                               .map(function(c) { return c.name })

    function start(fromGroup) {
        group = fromGroup
        if (runner.running) {
            stage = "results"
        } else {
            chosen = fromGroup !== "" ? ssh.groupMembers(fromGroup) : []
            stage = "choose"
        }
        openRow = -1
        open()
        command.field.forceActiveFocus()
    }
    function toggle(name, on) {
        var list = chosen.filter(function(n) { return n !== name })
        if (on)
            list.push(name)
        chosen = list
    }
    function run() {
        stage = "results"
        openRow = -1
        runner.run(chosen, command.text, parseInt(limit.box.currentText), timeout.values[timeout.currentIndex])
    }

    width: Math.min(720, parent ? parent.width - 2 * Theme.space4 : 720)
    height: Math.min(620, parent ? parent.height - 2 * Theme.space4 : 620)
    closePolicy: runner.running ? Popup.NoAutoClose : Popup.CloseOnEscape
    title: stage === "results" ? qsTr("Resultado em %1 servidores").arg(runner.total)
         : stage === "confirm" ? qsTr("Executar em %1 servidores?").arg(chosen.length) : qsTr("Executar em um grupo")
    subtitle: stage === "choose" ? qsTr("O mesmo comando em vários servidores, com o resultado de cada um. Não serve para comandos que pedem resposta: para eles, use \"Digitar em vários terminais\".") : ""
    iconName: production.length > 0 && stage === "confirm" ? "alert" : "server"
    tone: production.length > 0 && stage === "confirm" ? "danger" : "info"

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.space3

        // 1. Servidores e comando.
        ColumnLayout {
            visible: root.stage === "choose"
            spacing: Theme.space3
            Layout.fillWidth: true
            Layout.fillHeight: true
            RowLayout {
                spacing: Theme.space2
                Layout.fillWidth: true
                ZTextField {
                    id: command
                    objectName: "groupCommand"
                    label: qsTr("Comando")
                    placeholderText: "uptime"
                    field.font.family: Theme.fontMono
                    Layout.fillWidth: true
                }
                ZButton {
                    text: qsTr("Comandos salvos")
                    Layout.alignment: Qt.AlignBottom
                    onClicked: palette.start(true)
                }
            }
            RowLayout {
                spacing: Theme.space2
                Layout.fillWidth: true
                ZText { text: qsTr("Servidores: %1 escolhidos").arg(root.chosen.length); font.weight: Font.Medium; Layout.fillWidth: true }
                ZButton { text: qsTr("Todos"); kind: "subtle"; onClicked: root.chosen = root.available.map(function(c) { return c.name }) }
                ZButton { text: qsTr("Nenhum"); kind: "subtle"; onClicked: root.chosen = [] }
            }
            ListView {
                objectName: "groupServers"
                model: root.available
                clip: true
                ScrollBar.vertical: ScrollBar {}
                Accessible.role: Accessible.List
                Accessible.name: qsTr("Servidores")
                Layout.fillWidth: true
                Layout.fillHeight: true
                delegate: ZCheckBox {
                    required property var modelData
                    width: ListView.view.width
                    text: modelData.production ? qsTr("%1 · Produção").arg(modelData.name) : modelData.name
                    description: modelData.group !== "" ? modelData.address + " · " + modelData.group : modelData.address
                    checked: root.chosen.indexOf(modelData.name) >= 0
                    onToggled: {
                        var on = checked
                        checked = Qt.binding(function() { return root.chosen.indexOf(modelData.name) >= 0 })
                        root.toggle(modelData.name, on)
                    }
                }
            }
            RowLayout {
                spacing: Theme.space3
                Layout.fillWidth: true
                ZComboBox {
                    id: limit
                    label: qsTr("Ao mesmo tempo")
                    model: ["1", "5", "10", "20", "50"]
                    currentIndex: 2
                    Layout.fillWidth: true
                }
                ZComboBox {
                    id: timeout
                    readonly property var values: [30, 60, 300, 1800]
                    label: qsTr("Tempo máximo")
                    model: [qsTr("30 segundos"), qsTr("1 minuto"), qsTr("5 minutos"), qsTr("30 minutos")]
                    currentIndex: 1
                    Layout.fillWidth: true
                }
            }
        }

        // 2. Confirmar.
        ColumnLayout {
            visible: root.stage === "confirm"
            spacing: Theme.space3
            Layout.fillWidth: true
            Layout.fillHeight: true
            ZBanner {
                visible: root.production.length > 0
                tone: "danger"
                title: qsTr("Servidores de produção")
                text: root.production.join(", ")
                Layout.fillWidth: true
            }
            ZCard {
                padding: Theme.space3
                color: Theme.surfaceAlt
                Layout.fillWidth: true
                ZText { text: command.text; textFormat: Text.PlainText; font.family: Theme.fontMono; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
            }
            ScrollView {
                id: confirmScroll
                contentWidth: availableWidth
                clip: true
                Layout.fillWidth: true
                Layout.fillHeight: true
                ZText { width: confirmScroll.availableWidth; text: root.chosen.join("\n"); textFormat: Text.PlainText }
            }
        }

        // 3. Resultado.
        ColumnLayout {
            visible: root.stage === "results"
            spacing: Theme.space2
            Layout.fillWidth: true
            Layout.fillHeight: true
            ProgressBar {
                visible: root.runner.running
                from: 0
                to: Math.max(1, root.runner.total)
                value: root.runner.finished
                Accessible.name: qsTr("Servidores concluídos")
                Layout.fillWidth: true
            }
            ZText {
                objectName: "groupSummary"
                text: {
                    var a = root.runner.answers
                    if (root.runner.running)
                        return qsTr("Concluídos: %1 de %2").arg(root.runner.finished).arg(root.runner.total)
                    var parts = []
                    if (root.runner.failed > 0)
                        parts.push(qsTr("Falharam: %1.").arg(root.runner.failed))
                    if (a.length === 1 && a[0].count > 1)
                        parts.push(qsTr("Todos os %1 responderam igual.").arg(a[0].count))
                    else if (a.length > 1 && a[0].count > 1)
                        parts.push(qsTr("%1 servidores responderam igual; respostas diferentes: %2.").arg(a[0].count).arg(a.length - 1))
                    return parts.length > 0 ? parts.join(" ") : qsTr("Concluído.")
                }
                font.weight: Font.Medium
                Layout.fillWidth: true
            }
            ListView {
                id: results
                objectName: "groupResults"
                model: root.runner
                clip: true
                spacing: 2
                ScrollBar.vertical: ScrollBar {}
                Accessible.role: Accessible.List
                Accessible.name: qsTr("Resultado por servidor")
                Layout.fillWidth: true
                Layout.fillHeight: true
                delegate: ColumnLayout {
                    id: result
                    required property int index
                    required property string name
                    required property string state
                    required property string statusText
                    required property string duration
                    required property string output
                    readonly property bool bad: state === "failed" || state === "unreachable" || state === "timeout"
                    width: ListView.view.width
                    spacing: 0
                    ZListRow {
                        iconName: result.state === "ok" ? "check" : result.bad ? "alert" : result.state === "running" ? "play" : "info"
                        iconColor: result.state === "ok" ? Theme.success : result.bad ? Theme.danger : Theme.textMuted
                        title: result.name
                        subtitle: result.statusText
                        meta: result.duration
                        Layout.fillWidth: true
                        onClicked: root.openRow = root.openRow === result.index ? -1 : result.index
                        trailing: ZIcon {
                            visible: result.output !== ""
                            name: root.openRow === result.index ? "chevron-down" : "chevron-right"
                            size: Theme.iconSmall
                            color: Theme.textMuted
                        }
                    }
                    TextArea {
                        visible: root.openRow === result.index && result.output !== ""
                        text: visible ? result.output : ""
                        readOnly: true
                        textFormat: TextEdit.PlainText
                        color: Theme.text
                        font.family: Theme.fontMono
                        font.pointSize: Theme.fontCaption
                        wrapMode: TextEdit.WrapAnywhere
                        selectByMouse: true
                        Accessible.name: qsTr("Saída de %1").arg(result.name)
                        Layout.fillWidth: true
                        Layout.maximumHeight: 4000
                        background: Rectangle { color: Theme.surfaceAlt; radius: Theme.radius }
                    }
                }
            }
        }
    }

    footer: ZDialogFooter {
        leading: ZButton {
            objectName: "groupRetry"
            visible: root.stage === "results" && !root.runner.running && root.runner.failed > 0
            text: qsTr("Repetir só nos que falharam")
            onClicked: root.runner.retryFailed()
        }
        ZButton {
            visible: !root.runner.running
            text: root.stage === "choose" ? qsTr("Fechar") : qsTr("Voltar")
            onClicked: if (root.stage === "choose") root.close(); else root.stage = "choose"
        }
        ZButton {
            objectName: "groupContinue"
            visible: root.stage === "choose"
            enabled: root.chosen.length > 0 && command.text.trim() !== ""
            text: qsTr("Continuar")
            kind: "primary"
            onClicked: root.stage = "confirm"
        }
        ZButton {
            objectName: "groupRun"
            visible: root.stage === "confirm"
            text: root.production.length > 0 ? qsTr("Executar em produção") : qsTr("Executar")
            kind: root.production.length > 0 ? "danger" : "primary"
            onClicked: root.run()
        }
        ZButton {
            visible: root.stage === "results" && root.runner.running
            text: qsTr("Cancelar a execução")
            kind: "danger"
            onClicked: root.runner.cancel()
        }
        ZButton {
            visible: root.stage === "results" && !root.runner.running
            text: qsTr("Fechar")
            kind: "primary"
            onClicked: { root.runner.clear(); root.close() }
        }
    }

    CommandPalette { id: palette; onPicked: function(text) { command.text = text } }
}
