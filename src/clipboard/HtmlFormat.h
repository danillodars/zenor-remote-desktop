#pragma once

#include <string>
#include <string_view>

namespace zenor::clipboard {

// Formato "HTML Format" (CF_HTML) do Windows: payload UTF-8 com cabeçalho de
// offsets em bytes e marcadores StartFragment/EndFragment.
// Referência: MS-DOC "HTML Clipboard Format".

// Envolve um fragmento HTML no cabeçalho CF_HTML com offsets corretos.
[[nodiscard]] std::string wrapCfHtml(std::string_view fragmentUtf8);

// Extrai o fragmento de um payload CF_HTML. Usa os offsets do cabeçalho;
// recorre aos marcadores e, por fim, ao corpo inteiro. Retorna vazio se o
// payload não parecer CF_HTML.
[[nodiscard]] std::string unwrapCfHtml(std::string_view payload);

} // namespace zenor::clipboard
