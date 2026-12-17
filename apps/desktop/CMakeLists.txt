find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 DBus)

qt_standard_project_setup()

# Interface (tipos C++ + QML) numa biblioteca estática: o aplicativo e o
# teste de fumaça da interface usam o mesmo módulo QML.
qt_add_library(zenorui STATIC
    AppController.cpp
    AppController.h
    Appearance.cpp
    Appearance.h
    ConnectionListModel.cpp
    ConnectionListModel.h
    ConnectionOptions.cpp
    ConnectionOptions.h
    CredentialVault.cpp
    CredentialVault.h
    DesktopEnvironment.cpp
    DiagnosticsSupport.cpp
    DesktopEnvironment.h
    GroupRunner.cpp
    GroupRunner.h
    ProfilesModel.cpp
    ProfilesModel.h
    RemoteClipboardMime.cpp
    RemoteClipboardMime.h
    RemoteFiles.cpp
    RemoteFiles.h
    SessionViewModel.cpp
    SessionViewModel.h
    SessionItem.cpp
    SessionItem.h
    SshController.cpp
    SshController.h
    SshLink.cpp
    SshLink.h
    SshOptions.cpp
    SshOptions.h
    TerminalItem.cpp
    TerminalItem.h
    TerminalSession.cpp
    TerminalSession.h
    TerminalSettings.cpp
    TerminalSettings.h
    TerminalTabs.cpp
    TerminalTabs.h
    TransferManager.cpp
    TransferManager.h
    TunnelManager.cpp
    TunnelManager.h
    WindowModeController.cpp
    WindowModeController.h
)

set(ZENOR_QML_FILES
    qml/Theme.qml
    qml/Main.qml
    qml/HomePage.qml
    qml/ConnectionList.qml
    qml/ComputerField.qml
    qml/ConnectionEditor.qml
    qml/EditorBasic.qml
    qml/EditorDisplay.qml
    qml/EditorResources.qml
    qml/EditorPerformance.qml
    qml/EditorNetwork.qml
    qml/EditorAdvanced.qml
    qml/SessionWindow.qml
    qml/SessionToolbar.qml
    qml/MonitorWindow.qml
    qml/CredentialsDialog.qml
    qml/CertificateDialog.qml
    qml/CertificateDetailsDialog.qml
    qml/RdpReviewDialog.qml
    qml/HelpDialog.qml
    qml/PreferencesDialog.qml
    qml/ReportDialog.qml
    qml/TransfersPanel.qml
    qml/CommandPalette.qml
    qml/FilesPanel.qml
    qml/GroupRunDialog.qml
    qml/ImportDialog.qml
    qml/KeysDialog.qml
    qml/MacrosDialog.qml
    qml/PreferencesTerminal.qml
    qml/RemoteTransfersPanel.qml
    qml/SshCheck.qml
    qml/SshEditor.qml
    qml/SshEditorAdvanced.qml
    qml/SshEditorBasic.qml
    qml/SshEditorFiles.qml
    qml/SshEditorNetwork.qml
    qml/SshEditorTerminal.qml
    qml/SshEditorTunnels.qml
    qml/SshPromptDialog.qml
    qml/SshText.qml
    qml/SshTools.qml
    qml/TerminalPane.qml
    qml/TerminalTabButton.qml
    qml/TerminalWindow.qml
    qml/TunnelsDialog.qml
    qml/TunnelsPanel.qml
    # Componentes visuais (PRD do redesenho, VIS-02, VIS-03).
    qml/Icons.js
    qml/ZBanner.qml
    qml/ZButton.qml
    qml/ZCard.qml
    qml/ZCheckBox.qml
    qml/ZComboBox.qml
    qml/ZDialog.qml
    qml/ZDialogFooter.qml
    qml/ZEmptyState.qml
    qml/ZHelpTip.qml
    qml/ZIcon.qml
    qml/ZIconButton.qml
    qml/ZListRow.qml
    qml/ZLogo.qml
    qml/ZRadio.qml
    qml/ZSidebar.qml
    qml/ZStepper.qml
    qml/ZSwitch.qml
    qml/ZText.qml
    qml/ZTextField.qml
    qml/ZToast.qml
)
# Tokens do tema: um objeto só para toda a interface.
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
# Os arquivos ficam na raiz do módulo no qrc (qrc:/qt/qml/Zenor/Main.qml),
# ao lado do qmldir. Numa subpasta, a importação implícita da pasta passa
# na frente do módulo: o Theme deixa de ser singleton e os tipos de outras
# pastas falham quando o módulo não está também em disco (aplicativo
# instalado).
foreach(_qml IN LISTS ZENOR_QML_FILES)
    get_filename_component(_alias "${_qml}" NAME)
    set_source_files_properties(${_qml} PROPERTIES QT_RESOURCE_ALIAS "${_alias}")
endforeach()

qt_add_qml_module(zenorui
    URI Zenor
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/Zenor
    QML_FILES ${ZENOR_QML_FILES}
)

target_compile_definitions(zenorui PUBLIC
    ZENOR_VERSION="${PROJECT_VERSION}"
    ZENOR_HOMEPAGE="${PROJECT_HOMEPAGE_URL}")

target_link_libraries(zenorui PUBLIC
    zenorrdp
    zenorcore
    zenorplatform
    zenorssh
    zenorterminal
    util # forkpty (terminal deste computador)
    Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus
)

# Código gerado pelo Qt (cache do QML, registro de tipos) não segue o nosso
# -Wshadow; os avisos continuam valendo para o código do projeto.
function(zenor_relax_generated_warnings target)
    get_target_property(_sources ${target} SOURCES)
    foreach(_src IN LISTS _sources)
        if(_src MATCHES "/\\.rcc/|qmltyperegistrations|_qmlcache|plugin_.*\\.cpp|Plugin\\.cpp|_init\\.cpp")
            set_source_files_properties(${_src} TARGET_DIRECTORY ${target}
                PROPERTIES COMPILE_OPTIONS "-Wno-shadow;-Wno-unused-parameter")
        endif()
    endforeach()
endfunction()
zenor_relax_generated_warnings(zenorui)
if(TARGET zenoruiplugin)
    zenor_relax_generated_warnings(zenoruiplugin)
endif()

# Traduções: o texto-fonte é pt-BR; en-US é compilado com o lrelease do Qt.
find_program(LRELEASE_EXECUTABLE NAMES lrelease lrelease-qt6
             PATHS /usr/lib/qt6/bin /usr/lib/x86_64-linux-gnu/qt6/bin /usr/lib/aarch64-linux-gnu/qt6/bin)
set(_zenor_ts ${PROJECT_SOURCE_DIR}/i18n/zenor_en_US.ts)
set(_zenor_qm ${CMAKE_CURRENT_BINARY_DIR}/i18n/zenor_en_US.qm)

set(ZENOR_TRANSLATIONS OFF)
if(LRELEASE_EXECUTABLE AND EXISTS ${_zenor_ts})
    set(ZENOR_TRANSLATIONS ON)
    add_custom_command(OUTPUT ${_zenor_qm}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/i18n
        COMMAND ${LRELEASE_EXECUTABLE} -silent ${_zenor_ts} -qm ${_zenor_qm}
        DEPENDS ${_zenor_ts}
        VERBATIM)
    qt_add_resources(zenorui zenor_translations
        PREFIX /i18n
        BASE ${CMAKE_CURRENT_BINARY_DIR}/i18n
        FILES ${_zenor_qm})
else()
    message(WARNING "lrelease não encontrado (pacote qt6-l10n-tools): o aplicativo sai só em pt-BR")
endif()

qt_add_executable(zenor-remote-desktop main.cpp)
target_link_libraries(zenor-remote-desktop PRIVATE zenorui zenoruiplugin)
# O qt_standard_project_setup() grava RUNPATH $ORIGIN/../lib; o binário vai
# para /usr/bin e usa só bibliotecas do sistema (política do Debian).
set_target_properties(zenor-remote-desktop PROPERTIES INSTALL_RPATH "")
zenor_relax_generated_warnings(zenor-remote-desktop)

install(TARGETS zenor-remote-desktop
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if(ZENOR_BUILD_TESTS)
    # Teste de fumaça da interface: carrega cada tela sem servidor (plataforma
    # "offscreen") e falha com qualquer aviso do QML.
    qt_add_executable(test_ui_smoke ${PROJECT_SOURCE_DIR}/tests/ui/test_ui_smoke.cpp)
    target_link_libraries(test_ui_smoke PRIVATE zenorui zenoruiplugin)
    target_include_directories(test_ui_smoke PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    zenor_relax_generated_warnings(test_ui_smoke)
    add_test(NAME test_ui_smoke COMMAND test_ui_smoke ${CMAKE_CURRENT_BINARY_DIR}/ui-snapshots)
    add_test(NAME test_ui_smoke_en COMMAND test_ui_smoke ${CMAKE_CURRENT_BINARY_DIR}/ui-snapshots-en en)
    set_tests_properties(test_ui_smoke test_ui_smoke_en PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;WLOG_LEVEL=OFF"
        TIMEOUT 120)
    # Sem lrelease a tradução não é compilada: o teste en-US sai com 77 e o
    # ctest o mostra como pulado. Com lrelease, a tradução ausente é falha.
    if(NOT ZENOR_TRANSLATIONS)
        set_tests_properties(test_ui_smoke_en PROPERTIES SKIP_RETURN_CODE 77)
    endif()

    # Aviso de confiança de arquivos .rdp pelo caminho real do aplicativo
    # (AppController), sem servidor e sem janela.
    qt_add_executable(test_rdp_review ${PROJECT_SOURCE_DIR}/tests/ui/test_rdp_review.cpp)
    target_link_libraries(test_rdp_review PRIVATE zenorui)
    target_include_directories(test_rdp_review PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/tests/unit)
    zenor_relax_generated_warnings(test_rdp_review)
    add_test(NAME test_rdp_review COMMAND test_rdp_review)
    set_tests_properties(test_rdp_review PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WLOG_LEVEL=OFF"
        TIMEOUT 60)

    # Fila de transferências: nomes repetidos não se sobrescrevem.
    qt_add_executable(test_transfer_manager ${PROJECT_SOURCE_DIR}/tests/ui/test_transfer_manager.cpp)
    target_link_libraries(test_transfer_manager PRIVATE zenorui)
    target_include_directories(test_transfer_manager PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/tests/unit)
    zenor_relax_generated_warnings(test_transfer_manager)
    add_test(NAME test_transfer_manager COMMAND test_transfer_manager)
    set_tests_properties(test_transfer_manager PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 60)

    # Cofre de senhas fora da thread da interface, com um secret-tool falso.
    qt_add_executable(test_credential_vault ${PROJECT_SOURCE_DIR}/tests/ui/test_credential_vault.cpp)
    target_link_libraries(test_credential_vault PRIVATE zenorui)
    target_include_directories(test_credential_vault PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/tests/unit)
    zenor_relax_generated_warnings(test_credential_vault)
    add_test(NAME test_credential_vault
             COMMAND test_credential_vault ${PROJECT_SOURCE_DIR}/tests/unit/fake)
    set_tests_properties(test_credential_vault PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WLOG_LEVEL=OFF"
        TIMEOUT 60)

    # Abertura do aplicativo de cada jeito (última conexão, arquivo .rdp,
    # /edit, /v:): o computador chega ao campo e o primeiro diálogo aparece.
    qt_add_executable(test_ui_startup ${PROJECT_SOURCE_DIR}/tests/ui/test_ui_startup.cpp)
    # QtTest (do qt6-base-dev) só para simular teclas, que precisam passar
    # pelos atalhos da janela.
    find_package(Qt6 6.4 REQUIRED COMPONENTS Test Network)
    target_link_libraries(test_ui_startup PRIVATE zenorui zenoruiplugin Qt6::Test)
    target_include_directories(test_ui_startup PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/tests/unit)
    zenor_relax_generated_warnings(test_ui_startup)
    add_test(NAME test_ui_startup COMMAND test_ui_startup)
    set_tests_properties(test_ui_startup PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;WLOG_LEVEL=OFF"
        TIMEOUT 120)

    # As telas de SSH contra o sshd do OpenSSH, sem privilégios (pacotes
    # openssh-server, openssh-sftp-server e tmux). Sem eles, pulado.
    find_program(ZENOR_SSHD sshd PATHS /usr/sbin /usr/local/sbin)
    find_program(ZENOR_SFTP_SERVER sftp-server
                 PATHS /usr/lib/openssh /usr/libexec/openssh /usr/lib/ssh NO_DEFAULT_PATH)
    qt_add_executable(test_ui_ssh ${PROJECT_SOURCE_DIR}/tests/ui/test_ui_ssh.cpp)
    target_link_libraries(test_ui_ssh PRIVATE zenorui zenoruiplugin Qt6::Test Qt6::Network)
    target_include_directories(test_ui_ssh PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/tests/unit)
    zenor_relax_generated_warnings(test_ui_ssh)
    add_test(NAME test_ui_ssh COMMAND test_ui_ssh ${CMAKE_CURRENT_BINARY_DIR}/ui-snapshots-ssh
             "${ZENOR_SSHD}" "${ZENOR_SFTP_SERVER}")
    set_tests_properties(test_ui_ssh PROPERTIES SKIP_RETURN_CODE 77
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;WLOG_LEVEL=OFF"
        TIMEOUT 400)

    # Tokens do tema (PRD do redesenho, VIS-01): nenhuma cor "#rrggbb" nem
    # tamanho de fonte em pixels fora do Theme.qml.
    add_test(NAME theme_tokens
             COMMAND ${CMAKE_COMMAND} -DQML_DIR=${CMAKE_CURRENT_SOURCE_DIR}/qml
                     -P ${PROJECT_SOURCE_DIR}/scripts/check-theme-tokens.cmake)
endif()
