import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import Zenor

// Janela principal (PRD do redesenho, seção 7): tela inicial com o campo
// único e a lista de conexões; o editor de conexão abre ao lado (janela
// larga) ou no lugar da lista (janela estreita).
ApplicationWindow {
    id: root
    title: "Zenor"
    width: 1060
    height: 700
    minimumWidth: 440
    minimumHeight: 480
    color: Theme.background
    // Aberto por arquivo .rdp ou /v: vai direto para a sessão, como o MSTSC.
    visible: AppController.startupAction !== "connect" && AppController.startupAction !== "ssh"

    property bool showOptions: AppController.startupAction === "edit"
    property bool sshEditing: false      // o editor aberto é o das conexões SSH
    readonly property SshController ssh: AppController.ssh
    readonly property bool wide: width >= 1000
    readonly property var opts: AppController.options
    readonly property QtObject theme: Theme   // para os testes (contraste)

    // A paleta do estilo Basic segue o tema (menus, dicas, rolagem).
    function updatePalette() {
        Theme.applyPalette(root.palette)
    }
    Connections {
        target: AppController
        function onAppearanceChanged() { root.updatePalette() }
        function onCredentialsReady(info) { root.credentialsReady(info) }
        // O chaveiro do sistema está bloqueado, ou demora: dizer o que se espera.
        function onCredentialsWaiting() {
            setStatus(qsTr("Esperando o cofre de senhas do sistema. Se ele pedir, digite a senha do chaveiro."), "info")
            if (!root.visible)
                root.show()
        }
        function onCredentialsAbandoned() { setStatus("") }
        function onSaveCredentialsFailed() {
            setStatus(qsTr("Não foi possível guardar a senha no cofre de senhas do sistema."), "warning")
        }
    }

    // Janelas de sessão abertas (o QObject pai evita a coleta pelo JS).
    QtObject { id: sessionRegistry }

    function setStatus(text, tone) {
        home.statusTone = tone !== undefined ? tone : "danger"
        home.statusMessage = text
    }

    // Conectar com as opções atuais (também chamada pelos testes).
    function startConnection() {
        startConnectionAs(false)
    }

    // askOtherUser: "Conectar como outro usuário" pede usuário e senha
    // mesmo com uma senha salva.
    function startConnectionAs(askOtherUser) {
        setStatus("")
        var r = AppController.prepareConnection()
        if (!r.ok) {
            setStatus(r.message)
            if (!root.visible)
                root.show()
            return
        }
        if (r.remoteAppNeedsRail) {
            showDialog(remoteAppNotice)
            return
        }
        if (r.needsReview) {
            reviewDialog.load(r.review)
            showDialog(reviewDialog)
            return
        }
        askCredentialsAndConnect(askOtherUser === true)
    }

    // Os diálogos vivem nesta janela, que começa oculta quando o Zenor é
    // aberto direto para a sessão (arquivo .rdp ou /v:): mostrar um diálogo
    // é também mostrar a janela.
    function showDialog(dialog) {
        dialog.open()
        if (!root.visible)
            root.show()
    }

    function askCredentialsAndConnect(askOtherUser) {
        // Responde em onCredentialsReady, sem travar a janela.
        AppController.requestCredentials(askOtherUser === true)
    }

    function credentialsReady(c) {
        setStatus("")
        if (c.useSaved) {
            openSession(AppController.connectWithSavedCredentials())
            return
        }
        credentials.mode = "computer"
        credentials.computer = c.computer
        credentials.username = c.username
        credentials.password = ""
        credentials.errorText = ""
        showDialog(credentials)
    }

    function openSession(vm) {
        if (vm === null) {
            setStatus(AppController.lastError !== "" ? AppController.lastError
                                                     : qsTr("Não foi possível iniciar a conexão."))
            if (!root.visible)
                root.show()
            return
        }
        if (AppController.lastError !== "")
            setStatus(AppController.lastError, "warning")
        var component = Qt.createComponent("SessionWindow.qml")
        if (component.status !== Component.Ready) {
            setStatus(component.errorString())
            return
        }
        var win = component.createObject(sessionRegistry, { session: vm })
        win.endedBeforeConnecting.connect(function() {
            // Falhou ao conectar: a janela inicial volta para o usuário corrigir.
            if (!root.visible)
                root.show()
        })
        win.editConnectionRequested.connect(function(section) {
            root.editConnection(section)
        })
        win.retryRequested.connect(function() {
            Qt.callLater(root.startConnection)
        })
        win.raise()
        win.requestActivate()
    }

    // "Editar conexão" a partir de um erro (ERR-03): abre a seção certa.
    function editConnection(section) {
        if (!root.visible)
            root.show()
        root.raise()
        root.requestActivate()
        showOptions = true
        editor.showSection(section)
    }

    // --- SSH (PRD SSH) ------------------------------------------------------
    // 'prepared' é o resultado de ssh.prepare: {ok, error, confirm, ...}.
    function startSsh(prepared) {
        setStatus("")
        if (!prepared.ok) {
            setStatus(prepared.error)
            if (!root.visible)
                root.show()
            return
        }
        if (prepared.confirm) {
            sshConfirm.info = prepared
            showDialog(sshConfirm)
            return
        }
        openSsh(prepared, false)
    }
    function openSsh(prepared, allowProxyCommand) {
        var session = ssh.openPrepared(allowProxyCommand)
        if (session === null)
            return
        if (prepared.ignored && prepared.ignored.length > 0)
            setStatus(qsTr("O Zenor não aplica estas opções do ~/.ssh/config: %1").arg(prepared.ignored.join(", ")), "warning")
        openTerminal(session)
    }

    property var terminalWindows: []
    function terminalWindow(fresh) {
        if (!fresh && terminalWindows.length > 0) {
            for (var i = 0; i < terminalWindows.length; ++i)
                if (terminalWindows[i].active)
                    return terminalWindows[i]
            return terminalWindows[terminalWindows.length - 1]
        }
        var component = Qt.createComponent("TerminalWindow.qml")
        if (component.status !== Component.Ready) {
            setStatus(component.errorString())
            return null
        }
        var win = component.createObject(sessionRegistry)
        Theme.applyPalette(win.palette)
        win.newConnectionRequested.connect(function() {
            root.show()
            root.raise()
            root.requestActivate()
            home.computerField.forceActiveFocus()
        })
        win.openRequested.connect(function(session) { if (session !== null) win.addSession(session, true) })
        win.detachRequested.connect(function(session) { root.moveSession(win, root.terminalWindow(true), session) })
        win.joinRequested.connect(function(session) {
            var other = root.terminalWindows.filter(function(w) { return w !== win })[0]
            if (other !== undefined)
                root.moveSession(win, other, session)
        })
        win.tabListChanged.connect(root.rememberTabs)
        win.manageTunnelsRequested.connect(function() { root.showDialog(root.sshTools().tunnels); root.raise(); root.requestActivate() })
        win.finished.connect(function() {
            root.terminalWindows = root.terminalWindows.filter(function(w) { return w !== win })
            root.countWindows()
            win.close()
            win.destroy()
        })
        terminalWindows = terminalWindows.concat([win])
        countWindows()
        win.show()
        return win
    }
    function countWindows() {
        for (var i = 0; i < terminalWindows.length; ++i)
            terminalWindows[i].otherWindows = terminalWindows.length - 1
    }
    function openTerminal(session) {
        var win = terminalWindow(false)
        if (win === null) {
            ssh.dispose(session)
            return
        }
        win.addSession(session, true)
        win.raise()
        win.requestActivate()
    }
    // Separar e juntar (ABA-05): a sessão não percebe a troca.
    function moveSession(from, to, session) {
        if (to === null || session === null)
            return
        from.tabs.take(session)
        to.addSession(session, false)
        to.raise()
        to.requestActivate()
        if (from.tabs.count === 0)
            from.finished()
    }
    // As abas abertas, para a próxima vez (ABA-09). Fechar a última janela
    // inteira não passa por aqui: as abas dela são as que voltam.
    function rememberTabs() {
        var list = []
        for (var i = 0; i < terminalWindows.length; ++i)
            if (!terminalWindows[i].closing)
                terminalWindows[i].tabs.sessions().forEach(function(s) {
                    if (!s.local)
                        list.push(s.connectionName !== "" ? s.connectionName : "ssh://" + s.server)
                })
        ssh.rememberTabs(list)
    }
    function openSessions() {
        var list = []
        for (var i = 0; i < terminalWindows.length; ++i)
            list = list.concat(terminalWindows[i].tabs.sessions().filter(function(s) { return s.active && !s.local }))
        return list
    }
    function openGroup(names) {
        for (var i = 0; i < names.length; ++i) {
            var prepared = ssh.prepare(names[i])
            // O que precisa de confirmação não abre em lote.
            if (!prepared.ok || prepared.confirm)
                setStatus(qsTr("%1 não foi aberta: abra-a sozinha para ver o motivo.").arg(names[i]), "warning")
            else
                openSsh(prepared, false)
        }
    }
    function flushSshEditor() {
        if (sshEditorLoader.item)
            sshEditorLoader.item.flush()
    }
    function newSshConnection(address) {
        flushSshEditor()
        ssh.newConnection(address)
        AppController.connections.filter = ""
        sshEditorLoader.active = true
        sshEditing = true
        showOptions = true
        sshEditorLoader.item.showSection(0)
    }
    function sshTool(name) {
        if (name === "local")
            openTerminal(ssh.openLocal())
        else if (name === "tunnels")
            sshTools().tunnels.open()
        else if (name === "keys")
            sshTools().keys.start(openSessions())
        else if (name === "run")
            sshTools().groupRun.start("")
        else if (name === "export")
            exportSshDialog.open()
    }
    Connections {
        target: root.ssh
        function onSessionAttention(session) {
            for (var i = 0; i < root.terminalWindows.length; ++i) {
                var row = root.terminalWindows[i].tabs.indexOf(session)
                if (row >= 0) {
                    root.terminalWindows[i].tabs.activate(row)
                    root.terminalWindows[i].show()
                    root.terminalWindows[i].raise()
                    root.terminalWindows[i].requestActivate()
                }
            }
        }
    }
    Connections {
        target: root.ssh.tunnels
        function onFailed(message) { root.setStatus(message, "warning") }
        function onPromptLinkChanged() { if (root.ssh.tunnels.promptLink !== null && !root.visible) root.show() }
    }

    function newConnection() {
        sshEditing = false
        AppController.newConnection()
        AppController.connections.filter = ""
        showOptions = true
        editor.showSection(0)
    }

    function connectRow(row, otherUser) {
        var item = AppController.connections.get(row)
        if (item.protocol === "ssh") {
            AppController.connections.filter = ""
            clearAddress()
            startSsh(ssh.prepare(item.kind === "favorite" ? item.name : item.target))
            return
        }
        AppController.loadConnection(row)
        AppController.connections.filter = ""
        startConnectionAs(otherUser)
    }

    function clearAddress() {
        if (ssh.isSsh(AppController.options.address) || AppController.connections.filter !== "")
            AppController.options.address = ""
    }

    function editRow(row) {
        flushSshEditor()
        const ssh = AppController.connections.get(row).protocol === "ssh"
        if (ssh)
            sshEditorLoader.active = true
        sshEditing = ssh
        AppController.loadConnection(row)
        showOptions = true
    }

    function removeRow(row) {
        var name = AppController.removeConnection(row)
        if (name !== "")
            toast.show(qsTr("\"%1\" foi removida.").arg(name), qsTr("Desfazer"))
    }

    function reportSave(r) {
        if (!r.ok)
            setStatus(r.error)
        else if (r.signatureRemoved)
            setStatus(qsTr("Arquivo salvo. Ele era assinado; a assinatura foi removida porque o conteúdo mudou."), "info")
        else
            toast.show(qsTr("Arquivo salvo."))
    }

    function openFile(url) {
        var result = AppController.openRdpFile(url)
        if (!result.ok) {
            setStatus(result.error)
            return
        }
        var notes = result.warnings
        if (result.unrecognized.length > 0)
            notes.push(qsTr("Configurações mantidas no arquivo, sem efeito no Zenor: %1")
                       .arg(result.unrecognized.join(", ")))
        setStatus(notes.join("\n"), "warning")
        sshEditing = false
        showOptions = true
        editor.showSection(0)
    }

    Component.onCompleted: {
        updatePalette()
        if (AppController.startupMessages.length > 0)
            setStatus(AppController.startupMessages.join("\n"), "warning")
        if (AppController.startupAction === "connect")
            Qt.callLater(startConnection)
        else if (AppController.startupAction === "ssh")
            Qt.callLater(function() { root.startSsh(ssh.prepare(AppController.startupSsh.address, AppController.startupSsh.external)) })
        else if (AppController.startupAction === "")
            Qt.callLater(function() { root.openGroup(ssh.tabsToRestore()) })
        Qt.callLater(ssh.started)
    }

    // --- Cabeçalho -------------------------------------------------------
    header: Rectangle {
        implicitHeight: 52
        color: Theme.surface
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: Theme.space4
            anchors.rightMargin: Theme.space3
            spacing: Theme.space2
            ZLogo { size: 28 }
            ZText {
                text: "Zenor"
                role: "emphasis"
                Layout.fillWidth: true
            }
            ZIconButton {
                objectName: "preferencesButton"
                iconName: "settings"
                label: qsTr("Preferências")
                onClicked: preferences.open()
            }
            ZIconButton {
                objectName: "helpButton"
                iconName: "help"
                label: qsTr("Ajuda")
                onClicked: help.open()
            }
        }
    }

    // --- Conteúdo --------------------------------------------------------
    RowLayout {
        anchors.fill: parent
        spacing: 0

        HomePage {
            id: home
            visible: !root.showOptions || root.wide
            Layout.fillHeight: true
            Layout.fillWidth: !root.showOptions || !root.wide
            Layout.preferredWidth: root.showOptions && root.wide ? 420 : -1
            Layout.maximumWidth: root.showOptions && root.wide ? 420 : 820
            Layout.alignment: Qt.AlignHCenter
            onConnectRequested: root.startConnection()
            onConnectRow: function(row, otherUser) { root.connectRow(row, otherUser) }
            onEditRow: function(row) { root.editRow(row) }
            onExportRow: function(row) {
                AppController.loadConnection(row)
                saveAsDialog.open()
            }
            onRenameRow: function(row, name) {
                renameDialog.row = row
                renameDialog.name = name
                renameDialog.open()
            }
            onRemoveRow: function(row) { root.removeRow(row) }
            onNewConnectionRequested: root.newConnection()
            onOpenFileRequested: openDialog.open()
            onRdpDropped: function(file) { root.openFile(file) }
            onSshRequested: function(address) {
                AppController.connections.filter = ""
                AppController.options.address = ""
                root.startSsh(ssh.prepare(address))
            }
            onNewSshConnectionRequested: function(address) { root.newSshConnection(address) }
            onImportRequested: root.sshTools().importer.start()
            onToolRequested: function(name) { root.sshTool(name) }
            onOpenGroupRequested: function(group) { root.openGroup(ssh.groupMembers(group)) }
            onRunInGroupRequested: function(group) { root.sshTools().groupRun.start(group) }
        }
        Rectangle {
            visible: root.showOptions && root.wide
            color: Theme.border
            Layout.fillHeight: true
            implicitWidth: 1
        }
        ConnectionEditor {
            id: editor
            visible: root.showOptions && !root.sshEditing
            showBack: true
            Layout.fillWidth: true
            Layout.fillHeight: true
            onBackRequested: root.showOptions = false
            onConnectRequested: root.startConnection()
            onOpenRequested: openDialog.open()
            onSaveRequested: {
                var r = AppController.saveRdpFile()
                if (r.needsPath)
                    saveAsDialog.open()
                else
                    root.reportSave(r)
            }
            onSaveAsRequested: saveAsDialog.open()
            onEditCredentialsRequested: {
                credentials.mode = "edit"
                credentials.computer = root.opts.address
                credentials.username = AppController.savedCredentialUser
                credentials.password = ""
                credentials.errorText = ""
                credentials.open()
            }
            onRemoveRequested: {
                var name = AppController.editingFavorite
                for (var i = 0; i < AppController.connections.count; ++i) {
                    var e = AppController.connections.get(i)
                    if (e.kind === "favorite" && e.name === name) {
                        root.removeRow(i)
                        break
                    }
                }
                AppController.newConnection()
                root.showOptions = false
            }
        }
        Loader {
            id: sshEditorLoader
            active: false // criado na primeira conexão SSH editada (NFR-23)
            visible: root.showOptions && root.sshEditing
            Layout.fillWidth: true
            Layout.fillHeight: true
            sourceComponent: sshEditorComponent
        }
        Component {
            id: sshEditorComponent
            SshEditor {
                showBack: true
                onBackRequested: root.showOptions = false
                onConnectRequested: { flush(); root.startSsh(root.ssh.prepareEditing()) }
                onManageTunnelsRequested: root.sshTools().tunnels.open()
                function rowOfEditing() {
                    var model = AppController.connections
                    for (var i = 0; i < model.count; ++i) {
                        var e = model.get(i)
                        if (e.kind === "favorite" && e.protocol === "ssh" && e.name === root.ssh.editing)
                            return i
                    }
                    return -1
                }
                onDuplicateRequested: { flush(); var row = rowOfEditing(); if (row >= 0) AppController.duplicateConnection(row) }
                onRemoveRequested: {
                    var row = rowOfEditing()
                    if (row >= 0)
                        root.removeRow(row)
                    root.showOptions = false
                }
            }
        }
    }

    // Atalhos da janela principal (AJU-01 lista todos).
    Shortcut {
        sequence: StandardKey.New
        onActivated: root.newConnection()
    }
    Shortcut {
        sequence: StandardKey.Open
        onActivated: openDialog.open()
    }
    Shortcut {
        sequences: [StandardKey.Find, "Ctrl+L"]
        onActivated: {
            root.showOptions = root.wide && root.showOptions
            home.computerField.forceActiveFocus()
        }
    }
    Shortcut {
        sequence: StandardKey.HelpContents
        onActivated: help.open()
    }
    Shortcut {
        sequence: "Ctrl+,"
        onActivated: preferences.open()
    }
    // Esc fecha o editor; sem editor, fecha a janela, como no MSTSC (CON-01).
    // Nunca com o foco num menu ou diálogo, que ficam com o Esc.
    readonly property bool focusInPopup: {
        for (let item = root.activeFocusItem; item; item = item.parent)
            if (item === Overlay.overlay)
                return true
        return false
    }
    Shortcut {
        objectName: "escapeShortcut"
        sequence: "Escape"
        enabled: !root.focusInPopup && !credentials.visible && !reviewDialog.visible
                 && !remoteAppNotice.visible && !renameDialog.visible && !help.visible
                 && !preferences.visible && !sshConfirm.visible && !(toolsLoader.item && toolsLoader.item.dialogVisible)
                 && !openDialog.visible && !saveAsDialog.visible
        onActivated: {
            if (root.showOptions)
                root.showOptions = false
            else
                root.close()
        }
    }

    ZToast {
        id: toast
        objectName: "toast"
        parent: Overlay.overlay
        onActionTriggered: AppController.undoRemove()
    }

    // --- Diálogos --------------------------------------------------------
    CredentialsDialog {
        id: credentials
        objectName: "credentialsDialog"
        vaultAvailable: AppController.credentialVaultAvailable && !AppController.publicMode
        onAccepted: {
            if (mode === "edit") {
                AppController.saveCredentials(username, password)
            } else {
                root.openSession(AppController.connectSession(username, password, remember))
            }
            password = ""
        }
        onRejected: {
            password = ""
            if (!root.visible)
                root.show()
        }
    }

    RdpReviewDialog {
        id: reviewDialog
        objectName: "reviewDialog"
        onConnectRequested: function(allowed, allowNoAuth, allowLegacy, remember) {
            AppController.applyReview(allowed, allowNoAuth, allowLegacy, remember)
            root.askCredentialsAndConnect(false)
        }
    }

    ZDialog {
        id: remoteAppNotice
        objectName: "remoteAppDialog"
        title: qsTr("Abrir a área de trabalho completa?")
        iconName: "monitor"
        ZText {
            width: parent ? parent.width : 400
            text: qsTr("Este arquivo abre só um programa (RemoteApp), em janelas próprias. O Zenor ainda não abre programas assim: o servidor recusaria a conexão.\n\nVocê pode abrir a área de trabalho completa deste computador, se o servidor permitir.")
        }
        footer: ZDialogFooter {
            ZButton { text: qsTr("Cancelar"); onClicked: remoteAppNotice.reject() }
            ZButton { text: qsTr("Abrir a área de trabalho"); kind: "primary"; onClicked: remoteAppNotice.accept() }
        }
        onAccepted: {
            AppController.openDesktopInsteadOfRemoteApp()
            root.startConnection()
        }
    }

    ZDialog {
        id: renameDialog
        objectName: "renameDialog"
        property int row: -1
        property alias name: renameField.text
        title: qsTr("Renomear conexão")
        onOpened: {
            renameField.field.selectAll()
            renameField.field.forceActiveFocus()
        }
        ZTextField {
            id: renameField
            width: parent ? parent.width : 400
            label: qsTr("Nome")
            onAccepted: renameDialog.accept()
        }
        footer: ZDialogFooter {
            ZButton { text: qsTr("Cancelar"); onClicked: renameDialog.reject() }
            ZButton {
                text: qsTr("Renomear")
                kind: "primary"
                enabled: renameField.text.trim() !== ""
                onClicked: renameDialog.accept()
            }
        }
        onAccepted: {
            if (renameField.text.trim() !== "" && !AppController.renameConnection(row, renameField.text.trim()))
                root.setStatus(qsTr("Já existe uma conexão com esse nome."))
        }
    }

    HelpDialog {
        id: help
        objectName: "helpDialog"
        onPreferencesRequested: {
            help.close()
            preferences.currentSection = 3
            preferences.open()
        }
    }
    PreferencesDialog { id: preferences }

    // Aberta por um link, ou com comando no ~/.ssh/config (LST-07, SSH-07).
    ZDialog {
        id: sshConfirm
        objectName: "sshConfirmDialog"
        property var info: ({})
        title: qsTr("Conectar a %1?").arg(info.server || "")
        iconName: "alert"
        tone: "warning"
        subtitle: info.external === true ? qsTr("Um link ou outro programa pediu esta conexão SSH. Continue só se você a esperava.") : ""
        ColumnLayout {
            width: parent ? parent.width : 400
            spacing: Theme.space2
            ZText {
                visible: (sshConfirm.info.proxyCommand || "") !== ""
                text: qsTr("O seu ~/.ssh/config manda executar este comando neste computador para chegar ao servidor:")
                Layout.fillWidth: true
            }
            ZCard {
                visible: (sshConfirm.info.proxyCommand || "") !== ""
                padding: Theme.space3
                color: Theme.surfaceAlt
                Layout.fillWidth: true
                ZText { text: sshConfirm.info.proxyCommand || ""; textFormat: Text.PlainText; font.family: Theme.fontMono; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
            }
            ZText {
                readonly property var jumps: sshConfirm.info.jumps || []
                visible: jumps.length > 0
                text: qsTr("Passa por: %1").arg(jumps.join(", "))
                muted: true
                Layout.fillWidth: true
            }
        }
        footer: ZDialogFooter {
            ZButton { text: qsTr("Cancelar"); onClicked: sshConfirm.reject() }
            ZButton {
                objectName: "sshConfirmConnect"
                text: (sshConfirm.info.proxyCommand || "") !== "" ? qsTr("Executar e conectar") : qsTr("Conectar")
                kind: "primary"
                onClicked: sshConfirm.accept()
            }
        }
        onAccepted: root.openSsh(info, (info.proxyCommand || "") !== "")
        onRejected: if (!root.visible) root.show()
    }
    // Criados no primeiro uso, ou quando um túnel tem algo a perguntar.
    Loader {
        id: toolsLoader
        active: false
        readonly property bool asked: root.ssh.tunnels.promptLink !== null || root.ssh.testLink !== null
        onAskedChanged: if (asked) active = true
        Component.onCompleted: if (asked) active = true
        sourceComponent: SshTools {
            ssh: root.ssh
            onImported: function(count) { toast.show(qsTr("Conexões importadas: %1").arg(count)) }
        }
    }
    function sshTools() {
        toolsLoader.active = true
        return toolsLoader.item
    }
    FileDialog {
        id: exportSshDialog
        title: qsTr("Exportar as conexões SSH")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "zenor-ssh"
        nameFilters: [qsTr("Conexões SSH do Zenor (*.zenor-ssh)")]
        onAccepted: {
            var problem = root.ssh.exportTo(selectedFile)
            if (problem !== "")
                root.setStatus(problem)
            else
                toast.show(qsTr("Conexões exportadas, sem senhas."))
        }
    }

    FileDialog {
        id: openDialog
        title: qsTr("Abrir arquivo .rdp")
        nameFilters: [qsTr("Arquivos de Área de Trabalho Remota (*.rdp)"), qsTr("Todos os arquivos (*)")]
        onAccepted: root.openFile(selectedFile)
    }

    FileDialog {
        id: saveAsDialog
        title: qsTr("Exportar como .rdp")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "rdp"
        nameFilters: [qsTr("Arquivos de Área de Trabalho Remota (*.rdp)")]
        onAccepted: root.reportSave(AppController.saveRdpFileAs(selectedFile))
    }
}
