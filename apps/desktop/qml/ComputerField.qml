import QtQuick
import QtQuick.Controls
import Zenor

// Campo "Computador" (PRD de paridade CON-02, CON-03): aceita nome,
// nome:porta, IPv4 e [IPv6]:porta num campo só, com a lista dos
// computadores usados recentemente; escolher um preenche o último usuário
// usado nele. Na tela inicial também filtra a lista de conexões
// (PRD do redesenho, INI-01): 'textEdited' só sai quando o usuário digita.
ComboBox {
    id: root
    objectName: "computerField"
    editable: true
    // Na tela inicial, também os endereços SSH usados antes (PRD SSH, LST-02).
    property bool allProtocols: false
    readonly property var recents: allProtocols ? AppController.recentAddresses : AppController.recentComputers
    onRecentsChanged: if (ready) load()
    currentIndex: -1
    editText: AppController.options.address
    implicitHeight: Math.max(Theme.controlHeight + 4, implicitContentHeight)
    font.pointSize: Theme.fontBody
    hoverEnabled: true
    property string placeholderText: qsTr("Nome ou endereço do computador")
    property string accessibleName: qsTr("Computador")
    signal textEdited(string text)
    signal submitted()

    Accessible.name: accessibleName

    // Ao terminar de ser montado, o ComboBox editável troca o editText pelo
    // texto do item atual, e aqui não há item atual: o campo fica vazio.
    // Até lá ele não escreve nas opções, senão apagaria o computador que
    // veio de um arquivo .rdp, do /v: ou da última conexão. Montado, repõe o
    // valor das opções e volta a acompanhá-las.
    property bool ready: false
    Component.onCompleted: load()
    // Uma lista nova faz o ComboBox escolher o primeiro item sozinho, o que
    // poria no campo um computador que ninguém pediu: a troca é feita com a
    // escrita nas opções suspensa.
    function load() {
        ready = false
        model = recents
        currentIndex = -1
        ready = true
        editText = Qt.binding(function() { return AppController.options.address })
    }

    onEditTextChanged: {
        if (ready && editText !== AppController.options.address)
            AppController.options.address = editText
    }
    onActivated: function(index) {
        var address = root.model[index]
        AppController.options.address = address
        if (allProtocols && AppController.ssh.isSsh(address))
            return
        var user = AppController.usernameForRecent(address)
        if (user !== "")
            AppController.options.username = user
        AppController.refreshSavedCredentials()
    }
    onAccepted: root.submitted()

    Connections {
        target: root.contentItem
        ignoreUnknownSignals: true
        function onEditingFinished() {
            AppController.refreshSavedCredentials()
        }
        function onTextEdited() {
            root.textEdited(root.contentItem.text)
        }
    }

    contentItem: TextField {
        leftPadding: Theme.space3
        rightPadding: Theme.space2
        text: root.editable ? root.editText : root.displayText
        enabled: root.editable
        autoScroll: root.editable
        readOnly: root.down
        inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhUrlCharactersOnly
        selectByMouse: true
        color: Theme.text
        placeholderText: root.placeholderText
        placeholderTextColor: Theme.textMuted
        selectionColor: Theme.accent
        selectedTextColor: Theme.textOnAccent
        font: root.font
        verticalAlignment: Text.AlignVCenter
        Accessible.name: root.accessibleName
        background: Item {}
    }
    indicator: ZIcon {
        x: root.width - width - Theme.space2
        y: (root.height - height) / 2
        name: "chevron-down"
        size: Theme.iconSmall
        color: Theme.textMuted
        visible: root.count > 0
    }
    background: Rectangle {
        radius: Theme.radius
        color: Theme.surface
        border.width: root.activeFocus || root.contentItem.activeFocus ? 2 : 1
        border.color: root.activeFocus || root.contentItem.activeFocus ? Theme.focus : Theme.borderStrong
    }

    ToolTip.text: qsTr("Exemplo: servidor01, servidor01:3390, 192.168.0.10 ou [2001:db8::1]")
    ToolTip.visible: hovered && AppController.options.address === ""
    ToolTip.delay: 600
}
