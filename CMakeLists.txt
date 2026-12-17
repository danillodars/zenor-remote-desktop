cmake_minimum_required(VERSION 3.22)

project(zenor-remote-desktop
    VERSION 0.5.0
    DESCRIPTION "Cliente RDP nativo para Debian e derivados, com experiência estilo MSTSC"
    HOMEPAGE_URL "https://github.com/danillodars/zenor-remote-desktop"
    LANGUAGES CXX)

option(ZENOR_BUILD_DESKTOP "Compilar o aplicativo desktop Qt/QML" ON)
option(ZENOR_BUILD_TESTS "Compilar testes unitários" ON)
option(ZENOR_WERROR "Tratar avisos como erros" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor)
if(ZENOR_WERROR)
    add_compile_options(-Werror)
endif()

include(GNUInstallDirs)

if(ZENOR_BUILD_TESTS)
    enable_testing()  # antes dos subdiretórios: apps/desktop também registra testes
endif()

add_subdirectory(src)

if(ZENOR_BUILD_DESKTOP)
    add_subdirectory(apps/desktop)
endif()

if(ZENOR_BUILD_TESTS)
    add_subdirectory(tests/unit)
    add_subdirectory(tests/integration)
endif()

# Dados de integração com o desktop (instalados mesmo em builds sem GUI para
# manter o pacote consistente).
# O GLib escolhe o aplicativo padrão de um tipo pela ordem do mimeinfo.cache
# (ordem de bytes dos nomes): a entrada de edição precisa vir depois da
# principal, senão dois cliques num .rdp abririam para editar. Por isso
# "zenor-remote-edit" e não "zenor-remote-desktop-edit" ('-' < '.').
install(FILES data/zenor-remote-desktop.desktop data/zenor-remote-edit.desktop
              data/zenor-remote-ssh.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/zenor-remote-desktop-mime.xml
        DESTINATION ${CMAKE_INSTALL_DATADIR}/mime/packages
        RENAME zenor-remote-desktop.xml)
install(FILES data/com.zenor.RemoteDesktop.metainfo.xml
        DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES data/icons/zenor-remote-desktop.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
# Versão monocromática para painéis e barras do sistema (PRD do redesenho, VIS-07).
install(FILES data/icons/zenor-remote-desktop-symbolic.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/symbolic/apps)
install(FILES data/zenor-remote-desktop.1
        DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)
