# Confere os tokens do tema (PRD do redesenho, VIS-01): nos arquivos QML,
# cores "#rrggbb"/"#aarrggbb", nomes de cor fixos e tamanhos de fonte em
# pixels só no Theme.qml.
# Uso: cmake -DQML_DIR=<pasta qml> -P check-theme-tokens.cmake
if(NOT QML_DIR)
    message(FATAL_ERROR "QML_DIR não definido")
endif()
file(GLOB_RECURSE _files "${QML_DIR}/*.qml")
set(_problems "")
foreach(_file IN LISTS _files)
    get_filename_component(_name "${_file}" NAME)
    if(_name STREQUAL "Theme.qml")
        continue()
    endif()
    file(STRINGS "${_file}" _lines)
    set(_n 0)
    foreach(_line IN LISTS _lines)
        math(EXPR _n "${_n} + 1")
        if(_line MATCHES "\"#[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]"
           OR _line MATCHES "pixelSize"
           OR _line MATCHES "olor: *\"(white|black|red|green|blue|gray|grey)\"")
            list(APPEND _problems "${_file}:${_n}: ${_line}")
        endif()
    endforeach()
endforeach()
if(_problems)
    list(JOIN _problems "\n" _text)
    message(FATAL_ERROR "Cor ou tamanho de fonte fora do Theme.qml:\n${_text}")
endif()
list(LENGTH _files _count)
message(STATUS "theme_tokens: ${_count} arquivos QML conferidos")
