# zenorcore: lógica de produto pura (C++20, sem Qt e sem FreeRDP).
# Mantém o protocolo e as políticas testáveis fora do compositor/GUI.
add_library(zenorcore STATIC
    core/BitmapCacheFile.cpp
    core/ConnectionProfile.cpp
    core/CommandLine.cpp
    core/Diagnostics.cpp
    core/DiagnosticLog.cpp
    core/FreeRdpCompat.cpp
    core/Paths.cpp
    core/ProfileStore.cpp
    core/RdpFile.cpp
    core/RdpFileMapper.cpp
    core/RdpTrust.cpp
    core/RecentConnections.cpp
    core/ReconnectPolicy.cpp
    core/Sha256.cpp
    core/UserName.cpp
    clipboard/HtmlFormat.cpp
    clipboard/DibFormat.cpp
    devices/DriveRedirection.cpp
    input/KeyboardLayouts.cpp
    input/KeyboardMapper.cpp
    input/KeyboardTranslator.cpp
    input/PointerEncoding.cpp
    display/DisplayGeometry.cpp
    display/MonitorLayout.cpp
    display/WindowMode.cpp
    transfer/TransferQueue.cpp
    transfer/PathSafety.cpp
    security/CertificatePolicy.cpp
    security/SecretToolStore.cpp
    ssh/ConfFile.cpp
    ssh/FileTransfer.cpp
    ssh/Importers.cpp
    ssh/KnownHosts.cpp
    ssh/SavedItems.cpp
    ssh/SftpClient.cpp
    ssh/SshConfig.cpp
    ssh/SshProfile.cpp
    ssh/Toolbox.cpp
)
target_include_directories(zenorcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
find_package(Threads REQUIRED)
target_link_libraries(zenorcore PUBLIC Threads::Threads)

# zenorplatform: integração com o ambiente gráfico (grabs X11, EWMH).
# No Wayland os stubs retornam false e a UI comunica a limitação.
add_library(zenorplatform STATIC
    platform/X11Integration.cpp
)
target_include_directories(zenorplatform PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
find_package(X11)
if(X11_FOUND)
    target_compile_definitions(zenorplatform PRIVATE ZENOR_HAVE_X11)
    target_link_libraries(zenorplatform PUBLIC X11::X11)
endif()

# zenorrdp: adaptador FreeRDP 3 (sem Qt). A GUI consome via callbacks.
find_package(PkgConfig REQUIRED)
pkg_check_modules(FREERDP REQUIRED IMPORTED_TARGET
    freerdp3 freerdp-client3 winpr3)

add_library(zenorrdp STATIC
    rdp/FreeRdpSession.cpp
    rdp/CliprdrBridge.cpp
    rdp/ErrorMapping.cpp
    rdp/FreeRdpLog.cpp
    rdp/SettingsMapper.cpp
)
target_include_directories(zenorrdp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(zenorrdp PUBLIC zenorcore PkgConfig::FREERDP)
# Headers do winpr 3.32 disparam avisos de deprecation internos.
target_compile_options(zenorrdp PRIVATE -Wno-deprecated-declarations)
target_link_libraries(zenorrdp PUBLIC Threads::Threads)

# zenorssh: conexões SSH com a libssh (sem Qt). Os formatos, o known_hosts e
# o SFTP ficam no núcleo, testados sem rede.
pkg_check_modules(LIBSSH REQUIRED IMPORTED_TARGET libssh>=0.10)
add_library(zenorssh STATIC
    ssh/NetConnect.cpp
    ssh/SshConnection.cpp
    ssh/SshKeys.cpp
    ssh/X11Auth.cpp
)
target_include_directories(zenorssh PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(zenorssh PUBLIC zenorcore PRIVATE PkgConfig::LIBSSH Threads::Threads)

# zenorterminal: emulação com a libvterm (sem Qt): tela, histórico, seleção,
# busca e o filtro do que o servidor pode pedir.
pkg_check_modules(VTERM REQUIRED IMPORTED_TARGET vterm>=0.3)
add_library(zenorterminal STATIC
    terminal/SequenceFilter.cpp
    terminal/Terminal.cpp
    terminal/TerminalText.cpp
)
target_include_directories(zenorterminal PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(zenorterminal PUBLIC zenorcore PRIVATE PkgConfig::VTERM)
