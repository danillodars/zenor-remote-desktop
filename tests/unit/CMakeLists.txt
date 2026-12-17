# Testes do núcleo puro: sem Qt e sem FreeRDP, rodam em qualquer ambiente.
set(ZENOR_UNIT_TESTS
    test_rdpfile
    test_keyboardmapper
    test_core_politicas
    test_transfer
    test_profilestore
    test_clipboard_formats
    test_rdp_fidelity
    test_keyboard_translator
    test_conexao
    test_bitmap_cache
    test_rdp_trust
    test_freerdp_compat
    test_diagnostic_log
    test_window_mode
)

foreach(test_name IN LISTS ZENOR_UNIT_TESTS)
    add_executable(${test_name} ${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE zenorcore)
    target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()

# Entradas .desktop: qual abre um .rdp com dois cliques.
add_executable(test_desktop_entries test_desktop_entries.cpp)
target_include_directories(test_desktop_entries PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME test_desktop_entries COMMAND test_desktop_entries ${PROJECT_SOURCE_DIR}/data)

# Cofre de credenciais contra um secret-tool falso (sem chaveiro real).
add_executable(test_secret_tool_store test_secret_tool_store.cpp)
target_link_libraries(test_secret_tool_store PRIVATE zenorcore)
target_include_directories(test_secret_tool_store PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME test_secret_tool_store COMMAND test_secret_tool_store ${CMAKE_CURRENT_SOURCE_DIR}/fake)

# SSH: formatos, known_hosts, SFTP e utilidades (núcleo) e o emulador de
# terminal (libvterm), tudo sem rede.
foreach(test_name IN ITEMS test_ssh_core test_sftp)
    add_executable(${test_name} ${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE zenorcore)
    target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
endforeach()
add_test(NAME test_ssh_core COMMAND test_ssh_core)
# O servidor SFTP do OpenSSH (pacote openssh-sftp-server).
find_program(ZENOR_SFTP_SERVER sftp-server PATHS /usr/lib/openssh /usr/libexec/openssh /usr/lib/ssh)
add_test(NAME test_sftp COMMAND test_sftp ${ZENOR_SFTP_SERVER})
set_tests_properties(test_sftp PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
add_executable(test_terminal test_terminal.cpp)
target_link_libraries(test_terminal PRIVATE zenorterminal)
target_include_directories(test_terminal PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME test_terminal COMMAND test_terminal)
