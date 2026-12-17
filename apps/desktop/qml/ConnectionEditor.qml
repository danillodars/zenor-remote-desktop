import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Editor de conexão (PRD do redesenho, EDI-01 a EDI-08): substitui as
// cinco abas do MSTSC por seis seções em linguagem simples, com busca de
// opções (pelo nome novo ou pelo do Windows) e salvamento automático das
// conexões da lista.
Item {
    id: editor
    objectName: "connectionEditor"
    property bool showBack: false
    readonly property var opts: AppController.options
    readonly property var sections: [
        { title: qsTr("Básico"), icon: "monitor" },
        { title: qsTr("Tela"), icon: "fullscreen" },
        { title: qsTr("Recursos"), icon: "drive" },
        { title: qsTr("Desempenho"), icon: "gauge" },
        { title: qsTr("Segurança e rede"), icon: "shield" },
        { title: qsTr("Avançado"), icon: "settings" }
    ]
    property alias currentSection: sidebar.currentIndex

    signal backRequested()
    signal connectRequested()
    signal saveRequested()
    signal saveAsRequested()
    signal openRequested()
    signal editCredentialsRequested()
    signal removeRequested()

    function showSection(index) {
        sidebar.currentIndex = index
        scroller.ScrollBar.vertical.position = 0
    }

    // Busca de opções (EDI-05): título, seção e nomes alternativos (os do
    // MSTSC e os em inglês do arquivo .rdp).
    readonly property var searchIndex: [
        { t: qsTr("Nome da conexão"), s: 0, o: "opt_name",
          k: "name nome favorito" },
        { t: qsTr("Computador"), s: 0, o: "opt_address",
          k: "computer address full address host servidor endereço" },
        { t: qsTr("Usuário"), s: 0, o: "opt_username",
          k: "username user nome de usuário domínio login" },
        { t: qsTr("Grupo"), s: 0, o: "opt_group",
          k: "group pasta" },
        { t: qsTr("Senha salva"), s: 0, o: "",
          k: "password senha credenciais credentials cofre" },
        { t: qsTr("Sempre pedir a senha"), s: 0, o: "opt_promptForCredentials",
          k: "prompt for credentials sempre solicitar credenciais" },
        { t: qsTr("Reconectar automaticamente"), s: 0, o: "opt_autoReconnect",
          k: "autoreconnection reconnect queda" },
        { t: qsTr("Tamanho da área de trabalho remota"), s: 1, o: "opt_fullscreen",
          k: "screen mode resolution resolução tela inteira fullscreen desktopwidth configuração da tela" },
        { t: qsTr("Usar todos os meus monitores"), s: 1, o: "opt_useMultimon",
          k: "use multimon monitores selectedmonitors" },
        { t: qsTr("Qualidade das cores"), s: 1, o: "opt_colorDepth",
          k: "session bpp color depth cores bits" },
        { t: qsTr("Ajustar a resolução ao redimensionar"), s: 1, o: "opt_dynamicResolution",
          k: "dynamic resolution dinâmica" },
        { t: qsTr("Encolher a imagem para caber na janela"), s: 1, o: "opt_smartSizing",
          k: "smart sizing escala" },
        { t: qsTr("Barra da sessão em tela inteira"), s: 1, o: "opt_displayConnectionBar",
          k: "displayconnectionbar barra de conexão pin" },
        { t: qsTr("Som"), s: 2, o: "opt_audioMode",
          k: "audiomode áudio remoto audio reproduzir" },
        { t: qsTr("Microfone"), s: 2, o: "opt_audioCapture",
          k: "audiocapturemode gravar microphone" },
        { t: qsTr("Atalhos do Windows"), s: 2, o: "opt_keyboardHook",
          k: "keyboardhook combinações de teclas alt+tab" },
        { t: qsTr("Área de transferência"), s: 2, o: "opt_redirectClipboard",
          k: "redirectclipboard clipboard copiar colar" },
        { t: qsTr("Impressoras"), s: 2, o: "opt_redirectPrinters",
          k: "redirectprinters printer" },
        { t: qsTr("Arrastar arquivos para a sessão"), s: 2, o: "opt_fileDropEnabled",
          k: "drag drop tsclient transferência arquivos" },
        { t: qsTr("Pastas e unidades"), s: 2, o: "opt_redirectedDrives",
          k: "drivestoredirect drives unidades pendrive pasta pessoal" },
        { t: qsTr("Cartões inteligentes"), s: 2, o: "opt_redirectSmartcards",
          k: "redirectsmartcards smart card" },
        { t: qsTr("Chaves de segurança (WebAuthn)"), s: 2, o: "opt_redirectWebAuthn",
          k: "redirectwebauthn fido hello" },
        { t: qsTr("Câmeras"), s: 2, o: "opt_redirectCameras",
          k: "camerastoredirect webcam" },
        { t: qsTr("Portas seriais"), s: 2, o: "opt_redirectComPorts",
          k: "redirectcomports com serial" },
        { t: qsTr("Dispositivos USB"), s: 2, o: "opt_redirectUsb",
          k: "devicestoredirect usb" },
        { t: qsTr("Qualidade da imagem"), s: 3, o: "opt_connectionType",
          k: "connection type experiência velocidade lan modem banda larga" },
        { t: qsTr("Papel de parede"), s: 3, o: "opt_disableWallpaper",
          k: "disable wallpaper tela de fundo" },
        { t: qsTr("Letras suavizadas"), s: 3, o: "opt_allowFontSmoothing",
          k: "allow font smoothing suavização de fontes" },
        { t: qsTr("Transparências e sombras"), s: 3, o: "opt_allowDesktopComposition",
          k: "allow desktop composition composição" },
        { t: qsTr("Animações"), s: 3, o: "opt_disableMenuAnims",
          k: "disable menu anims full window drag arrastar" },
        { t: qsTr("Estilos visuais"), s: 3, o: "opt_disableThemes",
          k: "disable themes temas aparência" },
        { t: qsTr("Guardar imagens da tela"), s: 3, o: "opt_bitmapCache",
          k: "bitmapcachepersistenable cache de bitmaps persistente" },
        { t: qsTr("Gateway"), s: 4, o: "opt_gatewayUsageMethod",
          k: "gatewayhostname gatewayusagemethod rd gateway conectar de qualquer lugar" },
        { t: qsTr("Servidor SSH"), s: 4, o: "opt_sshServer",
          k: "ssh gateway tunnel túnel salto mobaxterm" },
        { t: qsTr("Verificação do computador"), s: 4, o: "opt_authenticationLevel",
          k: "authentication level autenticação de servidor certificado" },
        { t: qsTr("NLA"), s: 4, o: "opt_enableNla",
          k: "enablecredsspsupport network level authentication autenticação no nível da rede" },
        { t: qsTr("Segurança antiga, sem TLS"), s: 4, o: "opt_allowLegacyRdpSecurity",
          k: "rdp security legacy" },
        { t: qsTr("Sessão de administração"), s: 4, o: "opt_administrativeSession",
          k: "administrative session admin console" },
        { t: qsTr("Programa ao conectar"), s: 5, o: "",
          k: "alternate shell shell working directory programas iniciar" },
        { t: qsTr("RemoteApp"), s: 5, o: "",
          k: "remoteapplicationprogram remoteapp" }
    ]
    function searchOptions(text) {
        var q = text.trim().toLowerCase()
        if (q === "")
            return []
        var out = []
        for (var i = 0; i < searchIndex.length; ++i) {
            var e = searchIndex[i]
            if (e.t.toLowerCase().indexOf(q) >= 0 || e.k.indexOf(q) >= 0)
                out.push(e)
        }
        return out
    }

    // Salvamento automático das conexões da lista (EDI-06).
    Timer {
        id: autoSaveTimer
        interval: 700
        onTriggered: {
            AppController.autoSave()
            savedNote.flash()
        }
    }
    Connections {
        target: editor.opts
        function onEdited() {
            if (AppController.editingFavorite !== "")
                autoSaveTimer.restart()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Cabeçalho: voltar, nome, estado de salvamento e ações.
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: header.implicitHeight + 2 * Theme.space3
            color: Theme.surface
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
            RowLayout {
                id: header
                anchors.fill: parent
                anchors.leftMargin: Theme.space3
                anchors.rightMargin: Theme.space4
                spacing: Theme.space2
                ZIconButton {
                    visible: editor.showBack
                    iconName: "arrow-left"
                    label: qsTr("Voltar para a lista")
                    onClicked: editor.backRequested()
                }
                ColumnLayout {
                    spacing: 0
                    Layout.fillWidth: true
                    Layout.leftMargin: editor.showBack ? 0 : Theme.space2
                    ZText {
                        text: editor.opts.name !== "" ? editor.opts.name
                            : editor.opts.address !== "" ? editor.opts.address : qsTr("Nova conexão")
                        role: "title"
                        elide: Text.ElideRight
                        wrapMode: Text.NoWrap
                        Layout.fillWidth: true
                        Accessible.role: Accessible.Heading
                    }
                    ZText {
                        id: savedNote
                        property bool justSaved: false
                        function flash() { justSaved = true; savedTimer.restart() }
                        Timer { id: savedTimer; interval: 2500; onTriggered: savedNote.justSaved = false }
                        text: AppController.editingFavorite !== ""
                              ? (justSaved ? qsTr("Alterações salvas") : qsTr("Salva na lista · as alterações são salvas sozinhas"))
                              : AppController.currentFile !== ""
                                ? qsTr("Arquivo: %1").arg(AppController.currentFile)
                                : qsTr("Não salva · dê um nome para guardá-la na lista")
                        role: "caption"
                        muted: true
                        elide: Text.ElideMiddle
                        wrapMode: Text.NoWrap
                        Layout.fillWidth: true
                    }
                }
                ZButton {
                    objectName: "editorSaveButton"
                    visible: AppController.editingFavorite === ""
                    text: qsTr("&Salvar na lista")
                    iconName: "star"
                    enabled: editor.opts.address.trim() !== ""
                    onClicked: {
                        if (editor.opts.name.trim() === "")
                            editor.opts.name = editor.opts.address.trim()
                        AppController.saveFavorite()
                    }
                }
                ZButton {
                    objectName: "editorConnectButton"
                    text: qsTr("Co&nectar")
                    kind: "primary"
                    iconName: "play"
                    enabled: editor.opts.address.trim() !== ""
                    onClicked: editor.connectRequested()
                }
                ZIconButton {
                    id: editorMore
                    objectName: "editorMenuButton"
                    iconName: "more"
                    label: qsTr("Mais ações")
                    onClicked: editorMenu.popup(editorMore, 0, editorMore.height)
                }
                Menu {
                    id: editorMenu
                    MenuItem { text: qsTr("Abrir arquivo .rdp..."); onTriggered: editor.openRequested() }
                    MenuItem {
                        text: qsTr("Salvar no arquivo")
                        enabled: AppController.currentFile !== ""
                        onTriggered: editor.saveRequested()
                    }
                    MenuItem { text: qsTr("Exportar como .rdp..."); onTriggered: editor.saveAsRequested() }
                    MenuSeparator {}
                    MenuItem {
                        text: qsTr("Remover da lista")
                        enabled: AppController.editingFavorite !== ""
                        onTriggered: editor.removeRequested()
                    }
                }
            }
        }

        RowLayout {
            spacing: 0
            Layout.fillWidth: true
            Layout.fillHeight: true

            // Seções e busca.
            Rectangle {
                color: Theme.background
                Layout.fillHeight: true
                implicitWidth: editor.width < 640 ? 64 : 220
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: Theme.space3
                    spacing: Theme.space3
                    TextField {
                        id: optionSearch
                        objectName: "optionSearch"
                        visible: editor.width >= 640
                        Layout.fillWidth: true
                        implicitHeight: Theme.controlHeight
                        leftPadding: Theme.space2 + Theme.iconSmall + Theme.space2
                        placeholderText: qsTr("Buscar opção")
                        placeholderTextColor: Theme.textMuted
                        color: Theme.text
                        font.pointSize: Theme.fontBody
                        selectByMouse: true
                        Accessible.name: qsTr("Buscar opção")
                        Keys.onDownPressed: results.forceActiveFocus()
                        onAccepted: if (results.count > 0) editor.pickResult(results.model[0])
                        background: Rectangle {
                            radius: Theme.radius
                            color: Theme.surface
                            border.width: optionSearch.activeFocus ? 2 : 1
                            border.color: optionSearch.activeFocus ? Theme.focus : Theme.borderStrong
                            ZIcon {
                                x: Theme.space2
                                anchors.verticalCenter: parent.verticalCenter
                                name: "search"
                                size: Theme.iconSmall
                                color: Theme.textMuted
                            }
                        }
                    }
                    ListView {
                        id: results
                        objectName: "optionSearchResults"
                        visible: optionSearch.text.trim() !== ""
                        model: editor.searchOptions(optionSearch.text)
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        keyNavigationEnabled: true
                        Accessible.role: Accessible.List
                        Accessible.name: qsTr("Opções encontradas")
                        delegate: ItemDelegate {
                            id: hit
                            required property var modelData
                            required property int index
                            width: ListView.view.width
                            hoverEnabled: true
                            highlighted: ListView.isCurrentItem && results.activeFocus
                            Accessible.name: modelData.t + ", " + editor.sections[modelData.s].title
                            onClicked: editor.pickResult(modelData)
                            Keys.onReturnPressed: editor.pickResult(modelData)
                            contentItem: ColumnLayout {
                                spacing: 0
                                Label {
                                    text: hit.modelData.t
                                    color: Theme.text
                                    font.pointSize: Theme.fontBody
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                                Label {
                                    text: editor.sections[hit.modelData.s].title
                                    color: Theme.textMuted
                                    font.pointSize: Theme.fontCaption
                                }
                            }
                            background: Rectangle {
                                radius: Theme.radius
                                color: hit.highlighted || hit.hovered ? Theme.surfaceHover : "transparent"
                            }
                        }
                    }
                    ZText {
                        visible: results.visible && results.count === 0
                        text: qsTr("Nenhuma opção com esse nome.")
                        muted: true
                        role: "caption"
                        Layout.fillWidth: true
                    }
                    ZSidebar {
                        id: sidebar
                        objectName: "editorSections"
                        visible: !results.visible
                        model: editor.sections
                        currentIndex: 0
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Accessible.name: qsTr("Seções da conexão")
                        compact: editor.width < 640
                    }
                }
            }

            ScrollView {
                id: scroller
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: availableWidth
                clip: true
                Item {
                    id: pages
                    readonly property var current: [basicPage, displayPage, resourcesPage, performancePage,
                                                    networkPage, advancedPage][sidebar.currentIndex]
                    readonly property real pageWidth: Math.min(720, width - 2 * Theme.space5)
                    width: scroller.availableWidth
                    implicitHeight: (current ? current.implicitHeight : 0) + 2 * Theme.space5
                    Rectangle {
                        id: flash
                        objectName: "optionHighlight"
                        z: 10
                        opacity: 0
                        radius: Theme.radius
                        color: "transparent"
                        border.width: 2
                        border.color: Theme.accent
                        SequentialAnimation {
                            id: flashAnimation
                            NumberAnimation { target: flash; property: "opacity"; to: 1; duration: Theme.animationFast }
                            PauseAnimation { duration: 1200 }
                            NumberAnimation { target: flash; property: "opacity"; to: 0; duration: Theme.animationNormal }
                        }
                    }
                    EditorBasic {
                        id: basicPage
                        x: Theme.space5; y: Theme.space5; width: pages.pageWidth
                        visible: pages.current === basicPage
                        onEditCredentialsRequested: editor.editCredentialsRequested()
                    }
                    EditorDisplay {
                        id: displayPage
                        x: Theme.space5; y: Theme.space5; width: pages.pageWidth
                        visible: pages.current === displayPage
                    }
                    EditorResources {
                        id: resourcesPage
                        x: Theme.space5; y: Theme.space5; width: pages.pageWidth
                        visible: pages.current === resourcesPage
                    }
                    EditorPerformance {
                        id: performancePage
                        x: Theme.space5; y: Theme.space5; width: pages.pageWidth
                        visible: pages.current === performancePage
                    }
                    EditorNetwork {
                        id: networkPage
                        x: Theme.space5; y: Theme.space5; width: pages.pageWidth
                        visible: pages.current === networkPage
                    }
                    EditorAdvanced {
                        id: advancedPage
                        x: Theme.space5; y: Theme.space5; width: pages.pageWidth
                        visible: pages.current === advancedPage
                    }
                }
            }
        }
    }

    function pickResult(entry) {
        optionSearch.text = ""
        showSection(entry.s)
        if (entry.o !== "")
            Qt.callLater(highlightOption, entry.o)
    }

    function findByName(item, name) {
        if (item.objectName === name)
            return item
        for (var i = 0; i < item.children.length; ++i) {
            var found = findByName(item.children[i], name)
            if (found !== null)
                return found
        }
        return null
    }

    // Leva a opção encontrada para a vista e a destaca por um instante.
    function highlightOption(name) {
        var target = findByName(pages.current, name)
        if (target === null)
            return
        var pos = target.mapToItem(pages, 0, 0)
        var flick = scroller.contentItem
        flick.contentY = Math.max(0, Math.min(pos.y - Theme.space5, flick.contentHeight - flick.height))
        flash.x = pos.x - Theme.space2
        flash.y = pos.y - Theme.space2
        flash.width = target.width + 2 * Theme.space2
        flash.height = target.height + 2 * Theme.space2
        flashAnimation.restart()
        target.forceActiveFocus()
    }
}
