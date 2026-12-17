import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Zenor

// Arquivos do servidor (PRD SSH, 7.4): navegação, operações, envio,
// recebimento e a fila de transferências, pela mesma conexão do terminal.
FocusScope {
    id: root
    objectName: "filesPanel"
    required property TerminalSession session
    readonly property RemoteFiles files: session.files
    property var selected: []          // linhas escolhidas
    property int anchorRow: 0
    property var pendingUpload: []

    function selectOnly(row) {
        selected = row >= 0 ? [row] : []
        anchorRow = Math.max(0, row)
        list.currentIndex = row
    }
    function pick(row, modifiers) {
        if (modifiers & Qt.ControlModifier) {
            var s = selected.slice()
            var at = s.indexOf(row)
            if (at >= 0)
                s.splice(at, 1)
            else
                s.push(row)
            selected = s
            anchorRow = row
            list.currentIndex = row
        } else if (modifiers & Qt.ShiftModifier) {
            var range = []
            for (var i = Math.min(anchorRow, row); i <= Math.max(anchorRow, row); ++i)
                range.push(i)
            selected = range
            list.currentIndex = row
        } else {
            selectOnly(row)
        }
    }
    function names() {
        return selected.map(function(r) { return files.get(r).name })
    }
    function askRemove() {
        if (selected.length > 0)
            removeDialog.open()
    }
    function askRename() {
        if (selected.length !== 1)
            return
        nameDialog.ask("rename", files.get(selected[0]).name)
    }
    function askDownload() {
        if (selected.length > 0)
            downloadDialog.open()
    }

    Connections {
        target: root.files
        function onPathChanged() { root.selectOnly(-1) }
        function onSelectRequested(row) {
            root.selectOnly(row)
            list.positionViewAtIndex(row, ListView.Contain)
        }
        function onOperationFailed(message) { problem.tone = "danger"; problem.text = message }
        function onNotice(message) { problem.tone = "info"; problem.text = message }
        function onConflict(item) { conflictDialog.ask(item) }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.space2
        spacing: Theme.space2

        RowLayout {
            spacing: 0
            Layout.fillWidth: true
            ZIconButton {
                iconName: "chevron-down"
                rotation: 180
                label: qsTr("Pasta de cima")
                enabled: root.files.available && root.files.path !== "/"
                onClicked: root.files.goUp()
            }
            ZIconButton {
                iconName: "refresh"
                label: qsTr("Atualizar")
                enabled: root.session.active
                onClicked: root.files.refresh()
            }
            TextField {
                id: pathField
                objectName: "remotePath"
                text: root.files.path
                enabled: root.session.active
                selectByMouse: true
                color: Theme.text
                font.pointSize: Theme.fontBody
                placeholderText: qsTr("Pasta do servidor")
                placeholderTextColor: Theme.textMuted
                implicitHeight: Theme.controlHeight
                Accessible.name: qsTr("Pasta do servidor")
                Layout.fillWidth: true
                onAccepted: root.files.open(text)
                Connections {
                    target: root.files
                    function onPathChanged() { pathField.text = root.files.path }
                }
                background: Rectangle {
                    radius: Theme.radius
                    color: Theme.surface
                    border.width: pathField.activeFocus ? 2 : 1
                    border.color: pathField.activeFocus ? Theme.focus : Theme.borderStrong
                }
            }
            ZIconButton {
                id: filesMore
                iconName: "more"
                label: qsTr("Mais ações com arquivos")
                onClicked: filesMenu.popup(filesMore, 0, filesMore.height)
            }
            Menu {
                id: filesMenu
                MenuItem { text: qsTr("Nova pasta..."); enabled: root.files.available; onTriggered: nameDialog.ask("folder", "") }
                MenuItem { text: qsTr("Novo arquivo..."); enabled: root.files.available; onTriggered: nameDialog.ask("file", "") }
                MenuItem { text: qsTr("Enviar pasta..."); enabled: root.files.available; onTriggered: uploadFolderDialog.open() }
                MenuSeparator {}
                MenuItem {
                    text: qsTr("Mostrar arquivos ocultos")
                    checkable: true
                    checked: root.files.showHidden
                    onTriggered: root.files.showHidden = checked
                }
                MenuItem {
                    text: qsTr("Seguir a pasta do terminal")
                    checkable: true
                    enabled: !root.session.filesOnly
                    checked: root.files.followTerminal
                    onTriggered: {
                        root.files.followTerminal = checked
                        // O servidor ainda não informa a pasta: oferece ativar (ARQ-07).
                        if (checked && root.session.directory === "")
                            root.session.offerShellIntegration()
                    }
                }
            }
        }

        ZBanner {
            id: problem
            visible: text !== ""
            tone: "danger"
            actionText: qsTr("Fechar")
            onActionTriggered: text = ""
            Layout.fillWidth: true
        }
        ZText {
            visible: root.files.message !== ""
            text: root.files.message
            muted: true
            Layout.fillWidth: true
        }

        ListView {
            id: list
            objectName: "remoteFileList"
            model: root.files
            clip: true
            focus: true
            activeFocusOnTab: true
            keyNavigationEnabled: true
            boundsBehavior: Flickable.StopAtBounds
            currentIndex: -1
            opacity: root.files.loading ? 0.5 : 1
            ScrollBar.vertical: ScrollBar {}
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Arquivos de %1").arg(root.files.path)
            Layout.fillWidth: true
            Layout.fillHeight: true

            Keys.onPressed: function(event) {
                var row = list.currentIndex
                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                    if (row >= 0) root.files.activate(row)
                } else if (event.key === Qt.Key_Backspace) {
                    root.files.goUp()
                } else if (event.key === Qt.Key_Delete) {
                    root.askRemove()
                } else if (event.key === Qt.Key_F2) {
                    root.askRename()
                } else if (event.key === Qt.Key_F5) {
                    root.files.refresh()
                } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
                    var next = Math.max(0, Math.min(list.count - 1, row + (event.key === Qt.Key_Up ? -1 : 1)))
                    root.pick(next, event.modifiers & Qt.ShiftModifier)
                } else if (event.key === Qt.Key_A && event.modifiers & Qt.ControlModifier) {
                    var all = []
                    for (var i = 0; i < list.count; ++i)
                        all.push(i)
                    root.selected = all
                } else {
                    return
                }
                event.accepted = true
            }

            delegate: Rectangle {
                id: row
                required property int index
                required property string name
                required property bool directory
                required property bool link
                required property string sizeText
                required property string dateText
                required property string owner
                required property string permissions
                required property bool hidden
                readonly property bool chosen: root.selected.indexOf(index) >= 0
                width: ListView.view.width
                height: rowLayout.implicitHeight + Theme.space2
                radius: Theme.radius
                color: chosen ? Theme.selection : area.containsMouse ? Theme.surfaceHover : "transparent"
                border.width: list.activeFocus && list.currentIndex === index ? 1 : 0
                border.color: Theme.focus
                Accessible.role: Accessible.ListItem
                Accessible.name: name + ", " + (directory ? qsTr("pasta") : link ? qsTr("link") : sizeText) + ", " + dateText
                Accessible.selected: chosen

                RowLayout {
                    id: rowLayout
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: Theme.space2
                    anchors.rightMargin: Theme.space2
                    spacing: Theme.space2
                    opacity: row.hidden ? 0.7 : 1
                    ZIcon {
                        name: row.directory ? "folder" : "file"
                        size: Theme.iconSmall + 2
                        color: row.directory ? Theme.accent : Theme.textMuted
                    }
                    ColumnLayout {
                        spacing: 0
                        Layout.fillWidth: true
                        Label {
                            text: row.link ? qsTr("%1 (link)").arg(row.name) : row.name
                            textFormat: Text.PlainText
                            color: Theme.text
                            font.pointSize: Theme.fontBody
                            elide: Text.ElideMiddle
                            Layout.fillWidth: true
                        }
                        Label {
                            text: [row.sizeText, row.dateText, row.permissions, row.owner].filter(function(t) { return t !== "" }).join(" · ")
                            textFormat: Text.PlainText
                            color: Theme.textMuted
                            font.pointSize: Theme.fontCaption
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }
                }
                MouseArea {
                    id: area
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    property point start
                    onPressed: function(mouse) {
                        list.forceActiveFocus()
                        start = Qt.point(mouse.x, mouse.y)
                        // Arrastar vários: não desfaz a escolha ao apertar.
                        if (!row.chosen || mouse.modifiers !== Qt.NoModifier)
                            root.pick(row.index, mouse.modifiers)
                    }
                    onPositionChanged: function(mouse) {
                        if (pressedButtons & Qt.LeftButton
                                && Math.abs(mouse.x - start.x) + Math.abs(mouse.y - start.y) > 12) {
                            start = Qt.point(1e6, 1e6)
                            root.files.startDrag(root.selected, area)
                        }
                    }
                    onClicked: function(mouse) {
                        if (mouse.button === Qt.RightButton)
                            rowMenu.popup()
                        else if (mouse.modifiers === Qt.NoModifier)
                            root.selectOnly(row.index)
                    }
                    onDoubleClicked: function(mouse) {
                        if (mouse.button === Qt.LeftButton)
                            root.files.activate(row.index)
                    }
                }
            }
            ZText {
                anchors.centerIn: parent
                width: parent.width - 2 * Theme.space4
                horizontalAlignment: Text.AlignHCenter
                visible: root.files.available && !root.files.loading && list.count === 0 && root.files.message === ""
                text: qsTr("Pasta vazia. Solte arquivos aqui para enviar.")
                muted: true
            }
            Menu {
                id: rowMenu
                MenuItem {
                    text: qsTr("Abrir")
                    enabled: root.selected.length === 1
                    onTriggered: root.files.activate(root.selected[0])
                }
                MenuItem { text: qsTr("Baixar..."); onTriggered: root.askDownload() }
                MenuSeparator {}
                MenuItem {
                    text: qsTr("Renomear...")
                    enabled: root.selected.length === 1
                    onTriggered: root.askRename()
                }
                MenuItem {
                    text: qsTr("Permissões...")
                    enabled: root.selected.length === 1
                    onTriggered: nameDialog.ask("mode", root.files.get(root.selected[0]).mode)
                }
                MenuItem {
                    text: qsTr("Copiar caminho")
                    onTriggered: AppController.copyToClipboard(root.selected.map(function(r) {
                        return root.files.fullPath(r) }).join("\n"))
                }
                MenuSeparator {}
                MenuItem { text: qsTr("Apagar..."); onTriggered: root.askRemove() }
            }

            DropArea {
                id: drop
                anchors.fill: parent
                keys: ["text/uri-list"]
                onEntered: function(drag) {
                    // O que saiu deste painel não volta para ele.
                    drag.accepted = root.files.available && drag.source !== null ? false : root.files.available
                }
                onDropped: function(event) {
                    if (event.hasUrls) {
                        event.accept(Qt.CopyAction)
                        root.files.upload(event.urls)
                    }
                }
            }
            Rectangle {
                anchors.fill: parent
                visible: drop.containsDrag
                radius: Theme.radius
                color: Theme.infoSurface
                border.color: Theme.accent
                border.width: 2
                opacity: 0.92
                ZText {
                    anchors.centerIn: parent
                    width: parent.width - 2 * Theme.space4
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Solte para enviar a %1").arg(root.files.path)
                }
            }
        }

        RowLayout {
            spacing: Theme.space2
            Layout.fillWidth: true
            ZButton {
                objectName: "uploadButton"
                text: qsTr("Enviar...")
                iconName: "upload"
                enabled: root.files.available
                onClicked: uploadDialog.open()
            }
            ZButton {
                objectName: "downloadButton"
                text: qsTr("Baixar...")
                iconName: "download"
                enabled: root.files.available && root.selected.length > 0
                onClicked: root.askDownload()
            }
            Item { Layout.fillWidth: true }
        }

        RemoteTransfersPanel {
            visible: root.files.transfers.count > 0
            files: root.files
            Layout.fillWidth: true
        }
    }

    // --- Diálogos ----------------------------------------------------------
    ZDialog {
        id: nameDialog
        objectName: "remoteNameDialog"
        property string mode: "folder"
        property int row: -1
        function ask(what, current) {
            mode = what
            row = root.selected.length === 1 ? root.selected[0] : -1
            nameField.text = current
            open()
            nameField.field.selectAll()
            nameField.field.forceActiveFocus()
        }
        title: mode === "folder" ? qsTr("Nova pasta") : mode === "file" ? qsTr("Novo arquivo")
             : mode === "mode" ? qsTr("Permissões") : qsTr("Renomear")
        ZTextField {
            id: nameField
            objectName: "remoteNameField"
            width: parent ? parent.width : 400
            label: nameDialog.mode === "mode" ? qsTr("Permissões em números") : qsTr("Nome")
            helpText: nameDialog.mode === "mode" ? qsTr("Três números: dono, grupo e outros. 644 = só o dono grava; 755 = todos executam.") : ""
            onAccepted: nameDialog.accept()
        }
        footer: ZDialogFooter {
            ZButton { text: qsTr("Cancelar"); onClicked: nameDialog.reject() }
            ZButton {
                text: nameDialog.mode === "folder" ? qsTr("Criar pasta") : nameDialog.mode === "file" ? qsTr("Criar arquivo")
                    : nameDialog.mode === "mode" ? qsTr("Mudar permissões") : qsTr("Renomear")
                kind: "primary"
                enabled: nameField.text.trim() !== ""
                onClicked: nameDialog.accept()
            }
        }
        onAccepted: {
            var text = nameField.text
            if (text.trim() === "")
                return
            if (mode === "folder")
                root.files.makeFolder(text)
            else if (mode === "file")
                root.files.makeFile(text)
            else if (mode === "mode")
                root.files.changeMode(row, text)
            else
                root.files.rename(row, text)
        }
    }

    ZDialog {
        id: removeDialog
        objectName: "remoteRemoveDialog"
        property var rows: []
        onAboutToShow: rows = root.selected.slice()
        title: rows.length === 1 ? qsTr("Apagar %1?").arg(root.files.get(rows[0]).name || "")
                                 : qsTr("Apagar %1 itens?").arg(rows.length)
        iconName: "trash"
        tone: "danger"
        subtitle: root.session.production
                  ? qsTr("%1 é um servidor de produção. Não há lixeira: o que for apagado não volta.").arg(root.session.name)
                  : qsTr("Serão apagados de %1. Não há lixeira: o que for apagado não volta.").arg(root.session.server)
        ZText {
            width: parent ? parent.width : 400
            text: removeDialog.visible ? root.names().slice(0, 12).join("\n") + (removeDialog.rows.length > 12 ? "\n..." : "") : ""
            textFormat: Text.PlainText
        }
        footer: ZDialogFooter {
            ZButton { text: qsTr("Cancelar"); onClicked: removeDialog.reject() }
            ZButton {
                objectName: "confirmRemoteRemove"
                text: qsTr("Apagar do servidor")
                kind: "danger"
                onClicked: removeDialog.accept()
            }
        }
        onAccepted: root.files.remove(rows)
    }

    ZDialog {
        id: conflictDialog
        objectName: "conflictDialog"
        property var item: ({})
        property bool answered: false
        function ask(info) {
            item = info
            answered = false
            all.checked = false
            open()
        }
        function answer(policy) {
            answered = true
            var forAll = all.checked
            close()
            root.files.resolveConflict(policy, forAll)
        }
        closePolicy: Popup.CloseOnEscape
        title: item.changed ? qsTr("%1 mudou no servidor").arg(item.name || "") : qsTr("%1 já existe").arg(item.name || "")
        iconName: "alert"
        tone: "warning"
        subtitle: item.changed
                  ? qsTr("Alguém alterou o arquivo depois que você o abriu. Substituir apaga essa alteração.")
                  : item.upload ? qsTr("No servidor, em %1.").arg(item.folder || "")
                                : qsTr("Neste computador, em %1.").arg(item.folder || "")
        ColumnLayout {
            width: parent ? parent.width : 400
            spacing: Theme.space3
            ZBanner {
                visible: conflictDialog.item.production === true
                tone: "danger"
                text: qsTr("%1 é um servidor de produção.").arg(root.session.name)
                Layout.fillWidth: true
            }
            ZCheckBox {
                id: all
                visible: (conflictDialog.item.waiting || 0) > 0 || root.files.transfers.activeCount > 1
                text: qsTr("Fazer o mesmo com os outros")
                Layout.fillWidth: true
            }
        }
        // Fechar sem escolher é pular.
        onClosed: if (!answered) answer(3)
        footer: ZDialogFooter {
            ZButton { text: qsTr("Pular"); onClicked: conflictDialog.answer(3) }
            ZButton { text: qsTr("Guardar os dois"); onClicked: conflictDialog.answer(1) }
            ZButton {
                objectName: "conflictReplace"
                text: qsTr("Substituir")
                kind: "danger"
                onClicked: conflictDialog.answer(2)
            }
        }
    }

    FileDialog {
        id: uploadDialog
        title: qsTr("Enviar arquivos")
        fileMode: FileDialog.OpenFiles
        onAccepted: root.files.upload(selectedFiles)
    }
    FolderDialog {
        id: uploadFolderDialog
        title: qsTr("Enviar pasta")
        onAccepted: root.files.upload([selectedFolder])
    }
    FolderDialog {
        id: downloadDialog
        title: qsTr("Baixar para a pasta")
        onAccepted: root.files.download(root.selected, selectedFolder)
    }
}
