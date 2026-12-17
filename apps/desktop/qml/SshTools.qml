import QtQuick
import Zenor

// Os diálogos das ferramentas SSH. A janela principal só cria isto no
// primeiro uso (NFR-23): quem usa só o RDP abre o Zenor tão depressa quanto
// antes.
Item {
    id: root
    property SshController ssh
    property alias tunnels: tunnelsDialog
    property alias keys: keysDialog
    property alias groupRun: groupRunDialog
    property alias importer: importDialog
    readonly property bool dialogVisible: tunnelsDialog.visible || keysDialog.visible
                                          || groupRunDialog.visible || importDialog.visible
    signal imported(int count)

    // As perguntas dos túneis e do teste de uma chave instalada.
    SshPromptDialog { objectName: "tunnelPrompt"; link: root.ssh.tunnels.promptLink }
    SshPromptDialog { objectName: "testPrompt"; link: root.ssh.testLink }
    TunnelsDialog { id: tunnelsDialog }
    KeysDialog { id: keysDialog }
    GroupRunDialog { id: groupRunDialog }
    ImportDialog { id: importDialog; onImported: function(count) { root.imported(count) } }
}
