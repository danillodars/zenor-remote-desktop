#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace zenor::transfer {

// Regras de segurança de caminhos para transferências (plano §10: rejeitar
// traversal, symlinks perigosos e escrita não autorizada).

// Limpa um nome de arquivo vindo do lado remoto: remove separadores, "..",
// caracteres de controle e nomes reservados; nunca retorna vazio.
[[nodiscard]] std::string sanitizeRemoteName(std::string_view name);

// Nome para gravar neste computador um arquivo do servidor SSH: mantém o
// ponto inicial (".bashrc") e o que o Linux aceita, e troca barras e
// controles. Vazio para "", "." e "..", que nunca são gravados.
[[nodiscard]] std::string safeLocalName(std::string_view name);

// Verifica lexicalmente que 'candidate' permanece dentro de 'root' após
// normalização (sem resolver symlinks; a checagem física é feita na escrita).
[[nodiscard]] bool isLexicallyWithin(const std::filesystem::path& root,
                                     const std::filesystem::path& candidate);

// Gera "nome (1).ext", "nome (2).ext", ... para resolver conflito sem
// sobrescrever (consulta 'exists'; injetável para teste).
[[nodiscard]] std::string nextAvailableName(const std::string& fileName,
                                            const std::function<bool(const std::string&)>& exists);

} // namespace zenor::transfer
