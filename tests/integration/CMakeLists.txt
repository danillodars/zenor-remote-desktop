# Testes de integração que não exigem Windows: a sessão real (FreeRdpSession)
# contra um servidor de teste feito com libfreerdp-server3.
find_package(PkgConfig REQUIRED)

# Perfil -> configurações do FreeRDP, sem servidor (PRD de robustez, ENG-04).
add_executable(test_settings_mapper test_settings_mapper.cpp)
target_link_libraries(test_settings_mapper PRIVATE zenorrdp)
target_include_directories(test_settings_mapper PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../unit)
add_test(NAME test_settings_mapper COMMAND test_settings_mapper)
set_tests_properties(test_settings_mapper PROPERTIES ENVIRONMENT "WLOG_LEVEL=OFF")

# SSH contra o sshd do OpenSSH, sem privilégios (pacote openssh-server). Sem
# ele, o teste aparece como pulado.
find_program(ZENOR_SSHD sshd PATHS /usr/sbin /usr/local/sbin)
pkg_check_modules(LIBSSH REQUIRED IMPORTED_TARGET libssh>=0.10)
add_executable(test_ssh_e2e test_ssh_e2e.cpp)
target_link_libraries(test_ssh_e2e PRIVATE zenorssh zenorterminal PkgConfig::LIBSSH)
target_include_directories(test_ssh_e2e PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../unit)
target_compile_options(test_ssh_e2e PRIVATE -Wno-deprecated-declarations) # servidor de senha da libssh
add_test(NAME test_ssh_e2e COMMAND test_ssh_e2e "${ZENOR_SSHD}" "${ZENOR_SFTP_SERVER}")
set_tests_properties(test_ssh_e2e PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 240)

find_program(ZENOR_OPENSSL_EXECUTABLE openssl)
pkg_check_modules(FREERDP_SERVER IMPORTED_TARGET freerdp-server3)

if(NOT FREERDP_SERVER_FOUND OR NOT ZENOR_OPENSSL_EXECUTABLE)
    message(STATUS "Testes de integração desligados (precisam de freerdp-server3 e openssl)")
    return()
endif()

add_executable(test_session_e2e test_session_e2e.cpp)
target_link_libraries(test_session_e2e PRIVATE zenorrdp PkgConfig::FREERDP_SERVER)
target_include_directories(test_session_e2e PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../unit)
target_compile_options(test_session_e2e PRIVATE -Wno-deprecated-declarations)

set(_e2e_cert ${CMAKE_CURRENT_BINARY_DIR}/e2e-cert.pem)
set(_e2e_key ${CMAKE_CURRENT_BINARY_DIR}/e2e-key.pem)
add_test(NAME test_session_e2e_certificado
         COMMAND ${ZENOR_OPENSSL_EXECUTABLE} req -x509 -newkey rsa:2048 -nodes
                 -keyout ${_e2e_key} -out ${_e2e_cert} -days 2 -subj /CN=zenor-teste)
set_tests_properties(test_session_e2e_certificado PROPERTIES FIXTURES_SETUP e2e_certificado)
add_test(NAME test_session_e2e COMMAND test_session_e2e ${_e2e_cert} ${_e2e_key})
set_tests_properties(test_session_e2e PROPERTIES FIXTURES_REQUIRED e2e_certificado TIMEOUT 180)

# A conexão pela janela real (QML) contra um servidor de teste: credenciais,
# aviso de certificado e sessão conectada. Só com o aplicativo desktop.
if(TARGET zenoruiplugin)
    # Os alvos importados do Qt valem por diretório: o de apps/desktop não
    # chega aqui.
    find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2)
    qt_add_executable(test_ui_session_e2e test_ui_session_e2e.cpp)
    target_link_libraries(test_ui_session_e2e PRIVATE zenorui zenoruiplugin PkgConfig::FREERDP_SERVER)
    target_include_directories(test_ui_session_e2e PRIVATE
        ${PROJECT_SOURCE_DIR}/apps/desktop ${CMAKE_CURRENT_SOURCE_DIR}/../unit)
    target_compile_options(test_ui_session_e2e PRIVATE -Wno-deprecated-declarations)
    zenor_relax_generated_warnings(test_ui_session_e2e)
    add_test(NAME test_ui_session_e2e COMMAND test_ui_session_e2e ${_e2e_cert} ${_e2e_key}
             "${ZENOR_SSHD}")
    set_tests_properties(test_ui_session_e2e PROPERTIES
        FIXTURES_REQUIRED e2e_certificado
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;WLOG_LEVEL=OFF"
        TIMEOUT 120)
endif()
