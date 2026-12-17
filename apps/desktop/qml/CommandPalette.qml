import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Comandos salvos (PRD SSH, ABA-11): procura, pede os campos, mostra o
// comando pronto e o entrega a quem abriu, sem executar. Também guarda,
// altera e apaga comandos.
ZDialog {
    id: root
    objectName: "commandPalette"
    readonly property SshController ssh: AppController.ssh
    property bool onlyPick: false        // na execução em grupo: escolher, não inserir
    property string stage: "list"        // list | fields | edit
    property var command: ({})
    property var values: ({})
    property string previousName: ""
    readonly property string ready: stage === "fields" ? ssh.fillCommand(command.command || "", values) : ""
    signal picked(string text)

    readonly property var found: {
        var q = search.text.trim().toLowerCase()
        return ssh.commands.filter(function(c) {
            return q === "" || (c.name + " " + c.group + " " + c.description + " " + c.command).toLowerCase().indexOf(q) >= 0
        })
    }

    function start(pick) {
        onlyPick = pick === true
        stage = "list"
        search.text = ""
        open()
        list.currentIndex = 0
        search.field.forceActiveFocus()
    }
    function choose(c) {
        command = c
        var v = {}
        var fields = ssh.commandFields(c.command)
        for (var i = 0; i < fields.length; ++i)
            v[fields[i].name] = fields[i].value
        values = v
        fieldList.model = fields
        stage = "fields"
        Qt.callLater(function() {
            if (fieldList.count > 0)
                fieldList.itemAt(0).takeFocus()
            else
                insertButton.forceActiveFocus()
        })
    }
    function edit(c) {
        previousName = c !== null ? c.name : ""
        nameField.text = c !== null ? c.name : ""
        groupField.text = c !== null ? c.group : ""
        descriptionField.text = c !== null ? c.description : ""
        commandField.text = c !== null ? c.command : ""
        editProblem.text = ""
        stage = "edit"
        nameField.field.forceActiveFocus()
    }
    function finish() {
        var text = ready
        values = {}          // um campo do tipo senha não fica na memória da tela
        fieldList.model = []
        close()
        root.picked(text)
    }
    onClosed: { values = ({}); fieldList.model = [] }

    width: Math.min(620, parent ? parent.width - 2 * Theme.space4 : 620)
    title: stage === "edit" ? (previousName !== "" ? qsTr("Editar comando") : qsTr("Novo comando"))
         : stage === "fields" ? (command.name || "") : qsTr("Comandos salvos")
    subtitle: stage === "fields" ? (command.description || "") : ""
    iconName: "terminal"

    ColumnLayout {
        width: parent ? parent.width : 560
        spacing: Theme.space3

        // Procurar.
        ColumnLayout {
            visible: root.stage === "list"
            spacing: Theme.space2
            Layout.fillWidth: true
            ZTextField {
                id: search
                objectName: "commandSearch"
                placeholderText: qsTr("Buscar comando")
                Layout.fillWidth: true
                onTextEdited: list.currentIndex = 0
                onAccepted: if (list.currentIndex >= 0 && list.currentIndex < root.found.length)
                                root.choose(root.found[list.currentIndex])
                onKeyPressed: function(event) {
                    if (event.key === Qt.Key_Down || event.key === Qt.Key_Up) {
                        list.currentIndex = Math.max(0, Math.min(list.count - 1, list.currentIndex + (event.key === Qt.Key_Down ? 1 : -1)))
                        event.accepted = true
                    }
                }
            }
            ListView {
                id: list
                model: root.found
                clip: true
                currentIndex: 0
                ScrollBar.vertical: ScrollBar {}
                Accessible.role: Accessible.List
                Accessible.name: qsTr("Comandos salvos")
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(300, contentHeight)
                delegate: ZListRow {
                    id: row
                    required property var modelData
                    width: ListView.view.width
                    highlighted: ListView.isCurrentItem
                    title: modelData.name
                    subtitle: modelData.description !== "" ? modelData.description : modelData.command
                    meta: modelData.group
                    onClicked: root.choose(modelData)
                    trailing: [
                        ZIconButton {
                            iconName: "edit"
                            label: qsTr("Editar %1").arg(row.modelData.name)
                            onClicked: root.edit(row.modelData)
                        },
                        ZIconButton {
                            iconName: "trash"
                            label: qsTr("Apagar %1").arg(row.modelData.name)
                            onClicked: root.ssh.removeCommand(row.modelData.name)
                        }
                    ]
                }
            }
            ZText {
                visible: root.found.length === 0
                text: root.ssh.commands.length === 0
                      ? qsTr("Guarde aqui os comandos que você usa sempre. Um trecho como {serviço} vira um campo a preencher.")
                      : qsTr("Nenhum comando com esse texto.")
                muted: true
                Layout.fillWidth: true
            }
        }

        // Preencher.
        ColumnLayout {
            visible: root.stage === "fields"
            spacing: Theme.space3
            Layout.fillWidth: true
            Repeater {
                id: fieldList
                model: []
                ColumnLayout {
                    id: entry
                    required property var modelData
                    required property int index
                    readonly property bool choice: modelData.options.length > 0
                    function takeFocus() { (choice ? combo.box : plain.field).forceActiveFocus() }
                    function set(text) {
                        var v = Object.assign({}, root.values)
                        v[modelData.name] = text
                        root.values = v
                    }
                    Layout.fillWidth: true
                    ZTextField {
                        id: plain
                        objectName: "commandField" + entry.index
                        visible: !entry.choice
                        label: entry.modelData.name
                        echoMode: entry.modelData.secret ? TextInput.Password : TextInput.Normal
                        Component.onCompleted: text = entry.modelData.value
                        onTextEdited: entry.set(text)
                        onAccepted: if (entry.index + 1 < fieldList.count) fieldList.itemAt(entry.index + 1).takeFocus(); else root.finish()
                        Layout.fillWidth: true
                    }
                    ZComboBox {
                        id: combo
                        visible: entry.choice
                        label: entry.modelData.name
                        model: entry.modelData.options
                        currentIndex: Math.max(0, entry.modelData.options.indexOf(entry.modelData.value))
                        onActivated: function(index) { entry.set(entry.modelData.options[index]) }
                        Layout.fillWidth: true
                    }
                }
            }
            ZText { text: qsTr("Comando pronto"); role: "caption"; muted: true; Layout.fillWidth: true }
            ZCard {
                padding: Theme.space3
                color: Theme.surfaceAlt
                Layout.fillWidth: true
                ZText {
                    objectName: "commandReady"
                    readonly property bool secret: fieldList.model.some(function(f) { return f.secret })
                    text: {
                        if (!secret)
                            return root.ready
                        var hidden = Object.assign({}, root.values)
                        fieldList.model.forEach(function(f) { if (f.secret) hidden[f.name] = "******" })
                        return root.ssh.fillCommand(root.command.command || "", hidden)
                    }
                    textFormat: Text.PlainText
                    font.family: Theme.fontMono
                    wrapMode: Text.WrapAnywhere
                    Layout.fillWidth: true
                }
            }
            ZText {
                visible: !root.onlyPick
                text: qsTr("O comando entra no terminal sem ser executado. Confira e tecle Enter.")
                role: "caption"
                muted: true
                Layout.fillWidth: true
            }
        }

        // Criar ou alterar.
        ColumnLayout {
            visible: root.stage === "edit"
            spacing: Theme.space3
            Layout.fillWidth: true
            ZTextField { id: nameField; objectName: "commandName"; label: qsTr("Nome"); Layout.fillWidth: true }
            ZTextField { id: groupField; label: qsTr("Grupo (opcional)"); Layout.fillWidth: true }
            ZTextField { id: descriptionField; label: qsTr("Descrição (opcional)"); Layout.fillWidth: true }
            ZTextField {
                id: commandField
                objectName: "commandText"
                label: qsTr("Comando")
                placeholderText: "systemctl status {serviço}"
                helpText: qsTr("{serviço} é um campo. {serviço=nginx} traz um valor padrão, {ação:start|stop} uma lista e {!senha} um campo que nunca é guardado.")
                field.font.family: Theme.fontMono
                Layout.fillWidth: true
            }
            ZText {
                text: qsTr("O comando fica em texto claro no disco. Não escreva senhas nele.")
                role: "caption"
                muted: true
                Layout.fillWidth: true
            }
            ZBanner { id: editProblem; visible: text !== ""; tone: "danger"; Layout.fillWidth: true }
        }
    }

    footer: ZDialogFooter {
        leading: ZButton {
            visible: root.stage === "list"
            text: qsTr("Novo comando")
            iconName: "plus"
            onClicked: root.edit(null)
        }
        ZButton {
            text: root.stage === "list" ? qsTr("Fechar") : qsTr("Voltar")
            onClicked: if (root.stage === "list") root.close(); else root.stage = "list"
        }
        ZButton {
            id: insertButton
            objectName: "commandInsert"
            visible: root.stage === "fields"
            text: root.onlyPick ? qsTr("Usar este comando") : qsTr("Inserir no terminal")
            kind: "primary"
            onClicked: root.finish()
            Keys.onReturnPressed: clicked()
        }
        ZButton {
            objectName: "commandSave"
            visible: root.stage === "edit"
            text: qsTr("Salvar comando")
            kind: "primary"
            onClicked: {
                editProblem.text = root.ssh.saveCommand(root.previousName, {
                    name: nameField.text, group: groupField.text,
                    description: descriptionField.text, command: commandField.text })
                if (editProblem.text === "")
                    root.stage = "list"
            }
        }
    }
}
