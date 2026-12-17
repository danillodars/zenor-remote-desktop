#pragma once

#include <filesystem>

namespace zenor::core {

// Cache persistente de bitmaps (bitmapcachepersistenable:i:1, padrão do
// MSTSC), no formato que o FreeRDP lê e grava.
//
// O canal gráfico (RDPGFX) do FreeRDP abre o arquivo para leitura assim que
// o servidor confirma as capacidades, e o canal falha se o arquivo não
// existe, não é da versão 3 ou está truncado: o Windows então derruba a
// conexão logo depois do logon. O cache legado (sem RDPGFX) grava a versão
// 2 no mesmo arquivo. Por isso, antes de cada conexão, o arquivo precisa
// ser um cache v3 íntegro; se não for, vira um cache v3 vazio.
//
// Formato v3: cabeçalho de 12 bytes ("RDP8bmp\0" + flags de 32 bits) e N
// entradas de 12 bytes (chave de 64 bits, largura e altura de 16 bits),
// cada uma seguida de largura x altura x 4 bytes de pixels.
//
// O conteúdo são pedaços da tela remota: a pasta fica 0700 e o arquivo 0600.

// Verdadeiro se o arquivo é um cache v3 que o FreeRDP lê sem erro.
[[nodiscard]] bool isValidBitmapCacheV3(const std::filesystem::path& file);

// Deixa 'file' pronto para a conexão (cria a pasta, valida, troca um
// arquivo inválido por um cache vazio, corrige permissões). Falso se não
// foi possível: nesse caso a conexão segue sem cache persistente.
[[nodiscard]] bool preparePersistentBitmapCache(const std::filesystem::path& file);

// Versões do FreeRDP em que o cache persistente fica desligado:
// core/FreeRdpCompat.h.

} // namespace zenor::core
