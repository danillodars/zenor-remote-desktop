import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import Zenor

// Janela de uma sessão RDP (PRD de paridade 8.4–8.7; PRD do redesenho
// SES-01 a SES-07, ERR-01 a ERR-03): superfície 1:1 com barras de rolagem
// ou ajustada à janela, tela inteira com a barra da sessão, etapas da
// conexão, reconexão sobre a última imagem, erro com o que fazer, fim da
// sessão, diálogos de certificado e senha e arrastar e soltar.
ApplicationWindow {
    id: root
    required property SessionViewModel session
    signal endedBeforeConnecting()
    // "Editar conexão" num erro: a seção do editor que resolve (ERR-03).
    signal editConnectionRequested(int section)
    // "Tentar de novo" / "Conectar de novo": nova conexão com as mesmas opções.
    signal retryRequested()

    title: qsTr("%1 — Zenor").arg(session.title)
    color: Theme.sessionBackground
    minimumWidth: 320
    minimumHeight: 240

    // O modo escolhido (janela, maximizada, tela inteira) não muda ao
    // minimizar (PRD janela e tela inteira, JAN-01 a JAN-06).
    readonly property bool fullscreen: windowMode.fullscreen
    readonly property bool maximized: windowMode.maximized
    readonly property bool connected: session.state === SessionViewModel.Connected
    readonly property bool reconnecting: session.state === SessionViewModel.Reconnecting
    readonly property bool multimonActive: session.multiMonitor && fullscreen
    readonly property var primaryLayout: {
        var layout = session.monitorLayout
        for (var i = 0; i < layout.length; ++i)
            if (layout[i].primary)
                return layout[i]
        return layout.length > 0 ? layout[0] : null
    }
    // Escala quando: smart sizing, resolução dinâmica ativa (o remoto segue
    // a janela) ou multimonitor em janela; senão, 1:1 com barras de rolagem.
    readonly property bool fit: session.smartSizing || session.displayControlActive
                                || (session.multiMonitor && !fullscreen)
    property bool everConnected: false
    property bool closeConfirmed: false
    property var pendingDrop: []
    property bool transfersVisible: false

    // A janela não cresce além da área de trabalho remota em 1:1 (PRD TEL-02);
    // maximizada, mostra a área centralizada (JAN-09).
    readonly property bool limitSize: !fit && !fullscreen && !maximized
    maximumWidth: limitSize && surface.contentWidth > 0 ? Math.max(minimumWidth, surface.contentWidth) : 16777215
    maximumHeight: limitSize && surface.contentHeight > 0 ? Math.max(minimumHeight, surface.contentHeight) : 16777215

    WindowModeController {
        id: windowMode
        objectName: "windowMode"
        window: root
        // JAN-14: o foco volta à sessão, a menos que um diálogo o tenha.
        onRestored: {
            if (root.connected && !root.focusOutsideSession)
                surface.captureInput()
        }
    }
    // O foco está num diálogo ou menu (fora da superfície e da barra).
    readonly property bool focusOutsideSession: {
        for (let item = root.activeFocusItem; item; item = item.parent)
            if (item === Overlay.overlay)
                return true
        return false
    }

    // Ctrl+Alt+Break e o botão da barra: tela inteira e o último modo em
    // janela, normal ou maximizada (JAN-04).
    function toggleFullscreen() {
        windowMode.toggleFullscreen()
    }

    // Pedido da sessão com a janela minimizada ou em segundo plano: alerta
    // na barra de tarefas, sem se restaurar sozinha (JAN-15).
    function demandAttention() {
        if (!root.active)
            root.alert(0)
    }

    // Categoria da falha -> seção do editor (0 Básico, 3 Desempenho,
    // 4 Segurança e rede).
    function sectionForError(category) {
        if (category === "tls" || category === "cert-rejected" || category === "nla" || category === "gateway"
                || category === "legacy-security" || category === "nla-required")
            return 4
        if (category === "dropped-after-logon")
            return 3
        return 0
    }
    readonly property bool canEdit: ["dns", "unreachable", "port-closed", "timeout", "tls", "cert-rejected", "nla",
                                     "credentials", "gateway", "dropped-after-logon", "legacy-security",
                                     "nla-required", "protocol"].indexOf(session.errorCategory) >= 0

    Component.onCompleted: {
        Theme.applyPalette(root.palette)
        var dpr = Screen.devicePixelRatio > 0 ? Screen.devicePixelRatio : 1
        width = Math.max(640, Math.min(session.desktopWidth / dpr, Screen.desktopAvailableWidth - 40))
        height = Math.max(480, Math.min(session.desktopHeight / dpr, Screen.desktopAvailableHeight - 80))
        if (session.multiMonitor && primaryLayout !== null)
            root.screen = Qt.application.screens[primaryLayout.screen]
        if (session.fullscreenRequested)
            root.showFullScreen()
        else
            root.show()
        // Só agora os avisos da sessão (certificado, credenciais) chegam: o
        // servidor pode ter respondido antes de esta janela existir.
        session.windowReady()
    }

    // Maximizar fica em janela, como no Windows (JAN-02; muda o TEL-05).
    onVisibilityChanged: function(v) {
        if (v === Window.FullScreen) {
            bar.revealFor(3000)
            // Dica de como sair, só na primeira vez (SES-04).
            if (!AppController.fullscreenHintShown) {
                AppController.fullscreenHintShown = true
                hint.show(qsTr("Para sair da tela inteira, aperte Ctrl+Alt+Break ou use a barra no topo."))
            }
        }
    }

    // Fechar pergunta antes e só desconecta (PRD TEL-08).
    onClosing: function(close) {
        if (root.connected && AppController.confirmDisconnect && !root.closeConfirmed) {
            close.accepted = false
            disconnectDialog.open()
            return
        }
        if (!root.everConnected)
            root.endedBeforeConnecting()
        // Desconecta já; o objeto da sessão só é liberado depois da janela
        // (onDestruction), para nenhum binding ler uma sessão destruída.
        root.session.stopSession()
        Qt.callLater(root.destroy)
    }
    Component.onDestruction: AppController.disposeSession(root.session)

    Connections {
        target: root.session
        function onStateChanged() {
            if (root.session.state === SessionViewModel.Connected) {
                root.everConnected = true
                surface.captureInput()
            } else if (root.session.state === SessionViewModel.Disconnected) {
                root.demandAttention() // erro ou fim da sessão
            }
        }
        function onCertificatePrompt(certificate) {
            certDialog.show(certificate)
            root.demandAttention()
        }
        function onCredentialsPrompt(username, isGateway, isPin) {
            root.demandAttention()
            credDialog.retry = false
            credDialog.mode = isPin ? "pin" : (isGateway ? "gateway" : "computer")
            credDialog.computer = root.session.host
            credDialog.username = username
            credDialog.password = ""
            credDialog.errorText = ""
            credDialog.open()
        }
        function onCredentialsRejected(username) {
            root.demandAttention()
            credDialog.retry = true
            credDialog.mode = "computer"
            credDialog.computer = root.session.host
            credDialog.username = username
            credDialog.password = ""
            credDialog.errorText = qsTr("Usuário ou senha incorretos para %1. Confira e digite de novo.").arg(root.session.host)
            credDialog.open()
        }
        function onTransferDriveChanged() {
            if (root.session.transferDriveReady && root.pendingDrop.length > 0) {
                root.session.transfers.enqueueFiles(root.pendingDrop)
                root.pendingDrop = []
                root.transfersVisible = true
            }
        }
        function onTransferDriveFailed(message) {
            hint.show(message)
        }
    }

    // --- Superfície ------------------------------------------------------
    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        interactive: false
        boundsBehavior: Flickable.StopAtBounds
        contentWidth: root.fit || root.multimonActive ? width : Math.max(width, surface.contentWidth)
        contentHeight: root.fit || root.multimonActive ? height : Math.max(height, surface.contentHeight)
        ScrollBar.horizontal: ScrollBar { policy: root.fit ? ScrollBar.AlwaysOff : ScrollBar.AsNeeded }
        ScrollBar.vertical: ScrollBar { policy: root.fit ? ScrollBar.AlwaysOff : ScrollBar.AsNeeded }

        SessionItem {
            id: surface
            objectName: "sessionSurface"
            // Maximizada sem ajuste: área remota centralizada (JAN-09).
            x: root.fit || root.multimonActive ? 0 : Math.max(0, (flick.width - width) / 2)
            y: root.fit || root.multimonActive ? 0 : Math.max(0, (flick.height - height) / 2)
            width: root.fit || root.multimonActive ? flick.width : Math.max(contentWidth, 1)
            height: root.fit || root.multimonActive ? flick.height : Math.max(contentHeight, 1)
            session: root.session
            viewport: root.multimonActive && root.primaryLayout !== null
                      ? Qt.rect(root.primaryLayout.x, root.primaryLayout.y, root.primaryLayout.width, root.primaryLayout.height)
                      : Qt.rect(0, 0, 0, 0)
            fitToWindow: root.fit || root.multimonActive
            drivesResolution: !root.session.multiMonitor
            focus: true
            visible: root.session.hasFrame && (root.connected || root.reconnecting)
            onConnectionBarRequested: bar.revealFor(4000)
            onFullscreenToggleRequested: root.toggleFullscreen()
        }
    }

    // Uma janela de tela inteira por monitor extra (PRD TEL-11).
    Instantiator {
        model: root.multimonActive ? root.session.monitorLayout.filter(function(m) { return !m.primary }) : []
        delegate: MonitorWindow {
            required property var modelData
            session: root.session
            layout: modelData
        }
        // Somem e voltam com a janela da sessão, fora da barra de tarefas
        // (JAN-10, JAN-11).
        onObjectAdded: function(index, object) { windowMode.addCompanion(object) }
        onObjectRemoved: function(index, object) { windowMode.removeCompanion(object) }
    }

    // --- Arrastar e soltar (recurso do Zenor; PRD CLP-06) -----------------
    DropArea {
        anchors.fill: parent
        enabled: root.session.fileDropEnabled && root.connected
        onDropped: function(drop) {
            if (!drop.hasUrls)
                return
            drop.accept()
            if (root.session.transferDriveReady) {
                root.session.transfers.enqueueFiles(drop.urls)
                root.transfersVisible = true
            } else {
                root.pendingDrop = drop.urls
                dropConsent.open()
            }
        }
    }

    // --- Etapas da conexão (SES-01) ----------------------------------------
    Rectangle {
        objectName: "connectingCard"
        anchors.centerIn: parent
        width: Math.min(440, parent.width - 2 * Theme.space5)
        height: connecting.implicitHeight + 2 * Theme.space5
        radius: Theme.radiusLarge
        color: Theme.surface
        visible: !root.session.hasFrame && (root.session.state === SessionViewModel.Idle
                 || root.session.state === SessionViewModel.Connecting
                 || root.session.state === SessionViewModel.Negotiating
                 || root.session.state === SessionViewModel.Connected
                 || root.reconnecting)
        ColumnLayout {
            id: connecting
            x: Theme.space5
            y: Theme.space5
            width: parent.width - 2 * Theme.space5
            spacing: Theme.space4
            RowLayout {
                spacing: Theme.space3
                Layout.fillWidth: true
                BusyIndicator {
                    running: parent.visible
                    implicitWidth: 32
                    implicitHeight: 32
                }
                ZText {
                    text: qsTr("Conectando a %1").arg(root.session.host)
                    role: "title"
                    elide: Text.ElideMiddle
                    wrapMode: Text.NoWrap
                    Layout.fillWidth: true
                    Accessible.role: Accessible.Heading
                }
            }
            ZStepper {
                objectName: "connectSteps"
                steps: [qsTr("Encontrar o computador"), qsTr("Verificar a segurança e entrar"),
                        qsTr("Abrir a área de trabalho")]
                current: root.session.state === SessionViewModel.Negotiating ? 1
                       : root.session.state === SessionViewModel.Connected ? 2 : 0
                Layout.fillWidth: true
            }
            ZButton {
                objectName: "cancelConnect"
                text: qsTr("Cancelar")
                Layout.alignment: Qt.AlignRight
                onClicked: { root.closeConfirmed = true; root.close() }
            }
        }
    }

    // --- Queda de rede: a última imagem fica escurecida (SES-02) -----------
    Rectangle {
        anchors.fill: parent
        visible: root.reconnecting && root.session.hasFrame
        color: Theme.sessionScrim
    }
    Rectangle {
        objectName: "reconnectBanner"
        visible: root.reconnecting && root.session.hasFrame
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: Theme.space6
        width: Math.min(560, parent.width - 2 * Theme.space4)
        height: reconnectRow.implicitHeight + 2 * Theme.space4
        radius: Theme.radiusLarge
        color: Theme.surface
        border.color: Theme.warning
        Accessible.role: Accessible.AlertMessage
        Accessible.name: qsTr("A conexão caiu. Tentando reconectar.")
        RowLayout {
            id: reconnectRow
            x: Theme.space4
            y: Theme.space4
            width: parent.width - 2 * Theme.space4
            spacing: Theme.space3
            BusyIndicator {
                running: parent.visible
                implicitWidth: 28
                implicitHeight: 28
                Layout.alignment: Qt.AlignTop
            }
            ColumnLayout {
                spacing: 2
                Layout.fillWidth: true
                ZText {
                    text: qsTr("A conexão caiu. Tentando reconectar…")
                    font.weight: Font.DemiBold
                    Layout.fillWidth: true
                }
                ZText {
                    text: qsTr("Tentativa %1 de %2. Seus programas continuam abertos no computador remoto.")
                          .arg(Math.max(1, root.session.reconnectAttempt)).arg(root.session.reconnectMaxAttempts)
                    muted: true
                    Layout.fillWidth: true
                }
                // A causa da última falha (PRD de robustez, ROB-04).
                ZText {
                    objectName: "reconnectReason"
                    visible: root.session.reconnectReason !== ""
                    text: qsTr("Última falha: %1").arg(root.session.reconnectReason)
                    role: "caption"
                    muted: true
                    Layout.fillWidth: true
                }
            }
            ZButton {
                objectName: "stopReconnect"
                text: qsTr("Parar")
                Layout.alignment: Qt.AlignTop
                onClicked: root.session.cancelReconnect()
            }
        }
    }

    // --- Erro ou fim da sessão (ERR-01 a ERR-03, SES-07) -------------------
    Rectangle {
        objectName: "endCard"
        readonly property bool failed: root.session.errorMessage !== ""
        anchors.centerIn: parent
        width: Math.min(540, parent.width - 2 * Theme.space5)
        height: Math.min(parent.height - 2 * Theme.space4, endColumn.implicitHeight + 2 * Theme.space5)
        radius: Theme.radiusLarge
        color: Theme.surface
        visible: root.session.state === SessionViewModel.Disconnected
        ScrollView {
            id: endScroll
            anchors.fill: parent
            anchors.margins: Theme.space5
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                id: endColumn
                width: endScroll.availableWidth
                spacing: Theme.space3
                RowLayout {
                    spacing: Theme.space3
                    Layout.fillWidth: true
                    Rectangle {
                        implicitWidth: 40
                        implicitHeight: 40
                        radius: 20
                        color: Theme.toneSurface(endCardTone.tone)
                        Layout.alignment: Qt.AlignTop
                        ZIcon {
                            id: endCardTone
                            readonly property string tone: root.session.errorMessage !== "" ? "danger" : "info"
                            anchors.centerIn: parent
                            name: root.session.errorMessage !== "" ? "alert" : "power"
                            color: Theme.toneColor(tone)
                        }
                    }
                    ZText {
                        objectName: "endTitle"
                        text: root.session.errorMessage !== "" ? root.session.errorMessage
                            : root.everConnected ? qsTr("A sessão foi encerrada.")
                            : qsTr("A conexão foi encerrada.")
                        role: "title"
                        Layout.fillWidth: true
                        Accessible.role: Accessible.Heading
                    }
                }
                ZText {
                    objectName: "endAdvice"
                    visible: text !== ""
                    text: root.session.errorAdvice !== "" ? root.session.errorAdvice
                        : root.session.errorMessage === ""
                          ? qsTr("Os programas abertos continuam no computador remoto até você sair do Windows. Conecte de novo para voltar a eles.")
                          : ""
                    Layout.fillWidth: true
                }

                // Arquivos que ficaram na pasta de transferência.
                ZBanner {
                    visible: root.session.stagingFileCount > 0
                    tone: "info"
                    text: qsTr("A pasta de arquivos enviados desta conexão tem %1 item(ns).").arg(root.session.stagingFileCount)
                    Layout.fillWidth: true
                }
                RowLayout {
                    visible: root.session.stagingFileCount > 0
                    spacing: Theme.space2
                    ZButton { text: qsTr("Abrir a pasta"); kind: "subtle"; iconName: "folder"; onClicked: root.session.openTransferDirectory() }
                    ZButton { text: qsTr("Esvaziar"); kind: "subtle"; iconName: "trash"; onClicked: root.session.clearTransferDirectory() }
                }

                // Detalhes técnicos, recolhidos (ERR-02).
                ColumnLayout {
                    visible: root.session.errorDetail !== ""
                    spacing: Theme.space1
                    Layout.fillWidth: true
                    ZButton {
                        id: detailsToggle
                        objectName: "errorDetailsToggle"
                        checkable: true
                        kind: "subtle"
                        iconName: checked ? "chevron-down" : "chevron-right"
                        text: qsTr("Detalhes técnicos")
                    }
                    ZText {
                        objectName: "errorDetail"
                        visible: detailsToggle.checked
                        text: root.session.errorDetail
                        font.family: Theme.fontMono
                        role: "caption"
                        muted: true
                        wrapMode: Text.WrapAnywhere
                        Layout.fillWidth: true
                    }
                }

                RowLayout {
                    spacing: Theme.space2
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.space2
                    // Categoria, código, hora, computador e versões, para o
                    // suporte (ROB-06).
                    ZButton {
                        objectName: "copyErrorDetails"
                        visible: root.session.errorDetail !== ""
                        text: copiedTimer.running ? qsTr("Copiado") : qsTr("Copiar detalhes")
                        iconName: copiedTimer.running ? "check" : "copy"
                        kind: "subtle"
                        onClicked: { root.session.copyErrorDetails(); copiedTimer.restart() }
                        Timer { id: copiedTimer; interval: 2000 }
                    }
                    Item { Layout.fillWidth: true }
                    ZButton {
                        objectName: "editConnection"
                        visible: root.session.errorMessage !== "" && root.canEdit
                        text: qsTr("Editar conexão")
                        iconName: "edit"
                        onClicked: {
                            root.editConnectionRequested(root.sectionForError(root.session.errorCategory))
                            root.close()
                        }
                    }
                    ZButton {
                        objectName: "closeSession"
                        text: qsTr("Fechar")
                        onClicked: root.close()
                    }
                    ZButton {
                        objectName: "retryConnect"
                        text: root.session.errorMessage !== "" ? qsTr("Tentar de novo") : qsTr("Conectar de novo")
                        iconName: "refresh"
                        kind: "primary"
                        onClicked: {
                            root.retryRequested()
                            root.close()
                        }
                    }
                }
            }
        }
    }

    // --- Barra da sessão (TEL-06, SES-03) ---------------------------------
    MouseArea {
        anchors.top: parent.top
        anchors.horizontalCenter: parent.horizontalCenter
        width: parent.width / 3
        height: 6
        hoverEnabled: true
        enabled: root.fullscreen && root.session.displayConnectionBar
        onEntered: bar.revealFor(2500)
    }

    SessionToolbar {
        id: bar
        objectName: "sessionToolbar"
        anchors.horizontalCenter: parent.horizontalCenter
        pinned: root.session.pinConnectionBar
        available: root.connected && ((root.fullscreen && root.session.displayConnectionBar) || manuallyRevealed)
        title: root.session.title
        fullscreen: root.fullscreen
        quality: root.session.networkQuality
        qualityText: root.session.networkDescription
        captureActive: surface.systemCaptureActive
        captureSupported: surface.systemCaptureSupported
        smartSizing: root.session.smartSizing
        transferCount: root.session.transfers !== null ? root.session.transfers.totalCount : 0
        onMinimizeRequested: windowMode.minimize()
        onRestoreRequested: root.toggleFullscreen()
        onCloseRequested: root.close()
        onCtrlAltDelRequested: root.session.sendCtrlAltDel()
        onCaptureToggleRequested: surface.toggleSystemCapture()
        onSmartSizingToggleRequested: root.session.smartSizing = !root.session.smartSizing
        onResourcesRequested: resourcesPopup.open()
        onTransfersRequested: root.transfersVisible = true
        onShortcutsRequested: {
            sessionHelp.currentSection = 1
            sessionHelp.open()
        }
    }

    // --- Painéis ---------------------------------------------------------
    Loader {
        active: root.session.transfers !== null
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        anchors.margins: Theme.space4
        width: Math.min(440, parent.width - 2 * Theme.space4)
        sourceComponent: TransfersPanel {
            visible: root.transfersVisible
            manager: root.session.transfers
            onCloseRequested: root.transfersVisible = false
        }
    }

    // "Esta sessão": recursos liberados e qualidade da conexão.
    ZDialog {
        id: resourcesPopup
        objectName: "sessionInfoDialog"
        title: qsTr("Esta sessão")
        subtitle: root.session.title
        iconName: "info"
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        ColumnLayout {
            width: parent ? parent.width : 400
            spacing: Theme.space2
            ZText { text: qsTr("Recursos deste computador no Windows"); font.weight: Font.DemiBold }
            Repeater {
                model: root.session.resources
                RowLayout {
                    required property var modelData
                    readonly property string tone: modelData.status === "active" ? "success"
                                                 : modelData.status === "requested" ? "info"
                                                 : modelData.status === "unavailable" ? "danger" : "warning"
                    spacing: Theme.space2
                    Layout.fillWidth: true
                    ZIcon {
                        name: modelData.status === "active" ? "check" : modelData.status === "requested" ? "info" : "alert"
                        color: Theme.toneColor(parent.tone)
                        size: Theme.iconSmall
                    }
                    ZText { text: modelData.name; Layout.fillWidth: true }
                    ZText {
                        // Desligado para contornar um defeito do FreeRDP (CMP-02):
                        // o motivo completo fica na dica.
                        text: modelData.status === "active" ? qsTr("ativo")
                              : modelData.status === "requested" ? qsTr("solicitado")
                              : modelData.status === "unavailable" ? qsTr("indisponível nesta instalação")
                              : modelData.status === "workaround" ? modelData.reason
                              : qsTr("não liberado pelo servidor")
                        muted: true
                        role: "caption"
                        ToolTip.visible: modelData.status === "workaround" && workaroundHover.hovered
                        ToolTip.text: modelData.detail !== undefined ? modelData.detail : ""
                        HoverHandler { id: workaroundHover }
                    }
                }
            }
            ZText {
                text: root.session.networkDescription
                muted: true
                Layout.fillWidth: true
                Layout.topMargin: Theme.space2
            }
        }
        footer: ZDialogFooter {
            ZButton { text: qsTr("Fechar"); kind: "primary"; onClicked: resourcesPopup.close() }
        }
    }

    // --- Diálogos --------------------------------------------------------
    CertificateDialog {
        id: certDialog
        objectName: "certificateDialog"
        onDecided: function(decision) { root.session.resolveCertificate(decision) }
    }

    // As perguntas do servidor SSH por onde a conexão passa (PRD SSH, SSH-09).
    SshPromptDialog { link: root.session.sshGateway }

    CredentialsDialog {
        id: credDialog
        objectName: "sessionCredentialsDialog"
        property bool retry: false
        vaultAvailable: AppController.credentialVaultAvailable && !AppController.publicMode
        onAccepted: {
            if (retry)
                root.session.retryWithCredentials(username, password, remember)
            else
                root.session.resolveCredentials(true, username, password, remember)
            password = ""
        }
        onRejected: {
            if (!retry)
                root.session.resolveCredentials(false, "", "", false)
            password = ""
        }
    }

    ZDialog {
        id: disconnectDialog
        objectName: "disconnectDialog"
        title: qsTr("Desconectar de %1?").arg(root.session.title)
        iconName: "power"
        ColumnLayout {
            width: parent ? parent.width : 400
            spacing: Theme.space3
            ZText {
                text: qsTr("Os programas continuam abertos no computador remoto. Para encerrar tudo, saia do Windows antes (Iniciar > Sair).")
                Layout.fillWidth: true
            }
            ZCheckBox {
                id: dontShow
                text: qsTr("Não perguntar de novo")
                Layout.fillWidth: true
            }
        }
        footer: ZDialogFooter {
            ZButton { text: qsTr("Cancelar"); onClicked: disconnectDialog.reject() }
            ZButton { text: qsTr("Desconectar"); kind: "primary"; onClicked: disconnectDialog.accept() }
        }
        onAccepted: {
            if (dontShow.checked)
                AppController.confirmDisconnect = false
            root.closeConfirmed = true
            root.close()
        }
    }

    ZDialog {
        id: dropConsent
        objectName: "dropConsentDialog"
        title: qsTr("Enviar arquivos para o computador remoto?")
        iconName: "upload"
        ZText {
            width: parent ? parent.width : 400
            text: qsTr("Os arquivos são copiados para uma pasta deste computador que aparece no Windows como a unidade Zenor (\\\\tsclient\\Zenor) durante esta sessão. No Windows, abra Este Computador e copie de lá para onde quiser.")
        }
        footer: ZDialogFooter {
            ZButton { text: qsTr("Cancelar"); onClicked: dropConsent.reject() }
            ZButton { text: qsTr("Enviar"); kind: "primary"; onClicked: dropConsent.accept() }
        }
        onAccepted: root.session.enableTransferDrive()
        onRejected: root.pendingDrop = []
    }

    HelpDialog { id: sessionHelp; objectName: "sessionHelpDialog" }

    ZToast {
        id: hint
        objectName: "sessionHint"
        parent: Overlay.overlay
        timeout: 6000
    }
}
