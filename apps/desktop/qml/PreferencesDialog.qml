import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Preferências do aplicativo (PRD do redesenho, PRF-01): aparência,
// idioma, senhas salvas, sessão e diagnóstico (log de diagnóstico do PRD
// de robustez, DIA-01, DIA-04, antes na Ajuda).
ZDialog {
    id: root
    objectName: "preferencesDialog"
    title: qsTr("Preferências")
    iconName: "settings"
    width: Math.min(760, parent ? parent.width - 2 * Theme.space4 : 760)
    height: Math.min(600, parent ? parent.height - 2 * Theme.space4 : 600)
    property alias currentSection: sidebar.currentIndex
    property var passwords: []

    function reloadPasswords() {
        passwords = AppController.savedPasswords()
    }
    onOpened: {
        reloadPasswords()
        AppController.refreshSavedPasswords()
    }
    Connections {
        target: AppController
        function onSavedPasswordsChanged() { root.reloadPasswords() }
    }

    RowLayout {
        anchors.fill: parent
        spacing: Theme.space4
        ZSidebar {
            id: sidebar
            objectName: "preferencesSections"
            model: [
                { title: qsTr("Aparência"), icon: "monitor" },
                { title: qsTr("Senhas salvas"), icon: "key" },
                { title: qsTr("Sessão"), icon: "fullscreen" },
                { title: qsTr("Diagnóstico"), icon: "file" },
                { title: qsTr("Terminal"), icon: "terminal" }
            ]
            currentIndex: 0
            implicitWidth: 190
            Layout.fillHeight: true
            Accessible.name: qsTr("Seções das preferências")
        }
        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            clip: true

            ColumnLayout {
                width: scroll.availableWidth
                spacing: Theme.space4

                // Aparência e idioma.
                ColumnLayout {
                    visible: sidebar.currentIndex === 0
                    spacing: Theme.space4
                    Layout.fillWidth: true
                    ZCard {
                        title: qsTr("Tema")
                        Layout.fillWidth: true
                        ColumnLayout {
                            objectName: "themeChoice"
                            spacing: 0
                            ZRadio {
                                objectName: "themeSystem"
                                text: qsTr("Igual ao sistema")
                                description: qsTr("Claro ou escuro conforme a preferência do Linux.")
                                checked: AppController.themeMode === 0
                                onToggled: if (checked) AppController.themeMode = 0
                            }
                            ZRadio {
                                objectName: "themeLight"
                                text: qsTr("Claro")
                                checked: AppController.themeMode === 1
                                onToggled: if (checked) AppController.themeMode = 1
                            }
                            ZRadio {
                                objectName: "themeDark"
                                text: qsTr("Escuro")
                                checked: AppController.themeMode === 2
                                onToggled: if (checked) AppController.themeMode = 2
                            }
                        }
                    }
                    ZCard {
                        title: qsTr("Idioma")
                        Layout.fillWidth: true
                        ZComboBox {
                            objectName: "languageChoice"
                            readonly property var codes: ["", "pt_BR", "en_US"]
                            model: [qsTr("Igual ao sistema"), "Português (Brasil)", "English (US)"]
                            currentIndex: Math.max(0, codes.indexOf(AppController.language))
                            onActivated: function(index) { AppController.language = codes[index] }
                            Layout.fillWidth: true
                        }
                        ZBanner {
                            visible: AppController.languageChangePending
                            tone: "info"
                            text: qsTr("O novo idioma vale a partir da próxima vez que o Zenor for aberto.")
                            Layout.fillWidth: true
                        }
                    }
                }

                // Senhas salvas (SEG-02).
                ColumnLayout {
                    visible: sidebar.currentIndex === 1
                    spacing: Theme.space3
                    Layout.fillWidth: true
                    ZText {
                        text: AppController.credentialVaultAvailable
                              ? qsTr("As senhas ficam no cofre de senhas do sistema, nunca em arquivos do Zenor.")
                              : qsTr("Indisponível: não há cofre de senhas neste computador. Instale o gnome-keyring (GNOME) ou o KWallet (KDE) e o pacote libsecret-tools.")
                        muted: true
                        Layout.fillWidth: true
                    }
                    Repeater {
                        model: root.passwords
                        ZListRow {
                            required property var modelData
                            iconName: "key"
                            title: modelData.label
                            subtitle: modelData.username
                            Layout.fillWidth: true
                            trailing: ZButton {
                                text: qsTr("Apagar")
                                kind: "danger"
                                Accessible.name: qsTr("Apagar a senha de %1").arg(modelData.label)
                                onClicked: AppController.forgetSavedPassword(modelData.target)
                            }
                        }
                    }
                    ZText {
                        objectName: "noSavedPasswords"
                        visible: AppController.credentialVaultAvailable && root.passwords.length === 0
                        text: qsTr("Nenhuma senha salva.")
                        Layout.fillWidth: true
                    }
                }

                // Sessão.
                ColumnLayout {
                    visible: sidebar.currentIndex === 2
                    spacing: Theme.space4
                    Layout.fillWidth: true
                    ZCard {
                        title: qsTr("Ao fechar")
                        Layout.fillWidth: true
                        ZSwitch {
                            objectName: "confirmDisconnect"
                            text: qsTr("Confirmar antes de desconectar")
                            description: qsTr("Pergunta antes de fechar a janela de uma sessão aberta.")
                            checked: AppController.confirmDisconnect
                            onToggled: AppController.confirmDisconnect = checked
                            Layout.fillWidth: true
                        }
                    }
                    ZCard {
                        title: qsTr("Arquivos transferidos")
                        subtitle: qsTr("Os arquivos arrastados para uma sessão ficam aqui, numa pasta por conexão.")
                        Layout.fillWidth: true
                        ZText {
                            text: AppController.transferBaseDirectory
                            font.family: Theme.fontMono
                            wrapMode: Text.WrapAnywhere
                            Layout.fillWidth: true
                        }
                        RowLayout {
                            spacing: Theme.space2
                            ZButton {
                                text: qsTr("Abrir a pasta")
                                iconName: "folder"
                                onClicked: AppController.openTransferBaseDirectory()
                            }
                            ZButton {
                                text: qsTr("Copiar caminho")
                                iconName: "copy"
                                kind: "subtle"
                                onClicked: AppController.copyToClipboard(AppController.transferBaseDirectory)
                            }
                        }
                    }
                }

                Loader {
                    active: sidebar.currentIndex === 4 || item !== null // criada na primeira visita
                    visible: sidebar.currentIndex === 4
                    sourceComponent: PreferencesTerminal {}
                    Layout.fillWidth: true
                }

                // Diagnóstico (DIA-01, DIA-04).
                ColumnLayout {
                    visible: sidebar.currentIndex === 3
                    spacing: Theme.space4
                    Layout.fillWidth: true
                    ZCard {
                        title: qsTr("Log de diagnóstico")
                        subtitle: qsTr("Registra os detalhes técnicos da conexão para o suporte achar a causa de um problema.")
                        Layout.fillWidth: true
                        ZSwitch {
                            id: logCheck
                            objectName: "diagnosticLogCheck"
                            text: qsTr("&Gravar log de diagnóstico")
                            readonly property bool logActive: AppController.diagnosticLogMode !== AppController.LogOff
                            checked: logActive
                            // O clique desfaz o vínculo do "checked": refeito para
                            // seguir o modo real (que volta a desligado depois da
                            // próxima conexão).
                            onToggled: {
                                AppController.diagnosticLogMode = checked
                                        ? (logAlways.checked ? AppController.LogAlways : AppController.LogNextConnection)
                                        : AppController.LogOff
                                checked = Qt.binding(function() { return logActive })
                            }
                            Layout.fillWidth: true
                        }
                        ColumnLayout {
                            Layout.leftMargin: Theme.space5
                            spacing: 0
                            enabled: logCheck.checked
                            ZRadio {
                                id: logNext
                                objectName: "diagnosticLogNextConnection"
                                text: qsTr("Só na próxima conexão")
                                checked: AppController.diagnosticLogMode !== AppController.LogAlways
                                onToggled: {
                                    if (checked)
                                        AppController.diagnosticLogMode = AppController.LogNextConnection
                                    checked = Qt.binding(function() {
                                        return AppController.diagnosticLogMode !== AppController.LogAlways })
                                    logAlways.checked = Qt.binding(function() {
                                        return AppController.diagnosticLogMode === AppController.LogAlways })
                                }
                            }
                            ZRadio {
                                id: logAlways
                                objectName: "diagnosticLogAlways"
                                text: qsTr("Sempre, até eu desligar")
                                checked: AppController.diagnosticLogMode === AppController.LogAlways
                                onToggled: {
                                    if (checked)
                                        AppController.diagnosticLogMode = AppController.LogAlways
                                    checked = Qt.binding(function() {
                                        return AppController.diagnosticLogMode === AppController.LogAlways })
                                    logNext.checked = Qt.binding(function() {
                                        return AppController.diagnosticLogMode !== AppController.LogAlways })
                                }
                            }
                        }
                        ZText {
                            text: (AppController.diagnosticLogFromCommandLine
                                   ? qsTr("Ligado nesta execução pela opção /log. ") : "")
                                  + qsTr("O log fica neste computador, em %1, e nunca contém senhas, teclas digitadas nem o conteúdo da área de transferência ou de arquivos. Ocupa no máximo 50 MB.")
                                    .arg(AppController.logDirectory)
                            role: "caption"
                            muted: true
                            Layout.fillWidth: true
                        }
                        RowLayout {
                            spacing: Theme.space2
                            ZButton {
                                objectName: "openLogDirectory"
                                text: qsTr("Abrir pasta de &logs")
                                iconName: "folder"
                                onClicked: AppController.openLogDirectory()
                            }
                            ZButton {
                                objectName: "preferencesReportButton"
                                text: qsTr("Relatório para o &suporte...")
                                iconName: "file"
                                onClicked: report.showReport()
                            }
                        }
                    }
                }
            }
        }
    }

    footer: ZDialogFooter {
        ZButton { text: qsTr("Fechar"); kind: "primary"; onClicked: root.close() }
    }

    ReportDialog { id: report; objectName: "preferencesReportDialog" }
}
