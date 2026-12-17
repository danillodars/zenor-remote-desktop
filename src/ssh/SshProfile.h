#pragma once

#include "ssh/ConfFile.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace zenor::ssh {

// Endereço digitado, de um link ou da linha de comando (PRD SSH, LST-02).
struct SshAddress {
    std::string user;
    std::string host;
    std::uint16_t port = 0; // 0 = não informada
};

// "servidor", "usuario@servidor:2222", "[2001:db8::1]:22". Recusa nomes que
// seriam opção de um programa ("-oX") e caracteres de controle.
[[nodiscard]] std::optional<SshAddress> parseSshAddress(std::string_view text);
// Só quando o texto diz que é SSH: "ssh://..." ou "ssh usuario@servidor
// [-p porta]". Um link com comando, parâmetro ou qualquer coisa além do
// endereço é recusado (LST-07).
[[nodiscard]] std::optional<SshAddress> parseExplicitSsh(std::string_view text);
[[nodiscard]] bool looksLikeSsh(std::string_view text);
[[nodiscard]] std::string formatSshAddress(const std::string& user, const std::string& host,
                                           std::uint16_t port);

enum class ProxyKind : std::uint8_t { None = 0, Socks5 = 1, Http = 2 };

// Uma conexão SSH salva. Nunca contém senha nem frase de chave.
struct SshProfile {
    std::string name;
    std::string group; // "Clientes/Norte": grupos dentro de grupos (LST-01)

    // Básico
    std::string host;
    std::uint16_t port = 22;
    std::string username;
    std::string color;       // "#rrggbb" ou vazio (TER-09)
    bool production = false; // LST-11

    // Segurança e rede
    std::string identityFile;
    bool useAgent = true;
    bool agentForwarding = false;
    bool promptForPassword = false;
    std::vector<std::string> jumps; // nome de conexão salva ou usuario@servidor:porta
    ProxyKind proxyKind = ProxyKind::None;
    std::string proxyHost;
    std::uint16_t proxyPort = 1080;
    int keepAliveSeconds = 60; // 0 = desligado
    bool autoReconnect = false;
    bool compression = false;
    bool legacyAlgorithms = false;

    // Terminal
    std::string command;
    bool keepOpenAfterCommand = true;
    bool persistentSession = false; // tmux no servidor (SSH-19)
    bool sendLocale = true;
    std::vector<std::string> environment; // "NOME=valor"
    std::string colorScheme;              // vazio = o das preferências
    std::string fontFamily;
    int fontSize = 0;
    int scrollback = 0;
    std::string charset;         // vazio = UTF-8
    bool backspaceCtrlH = false; // TER-14
    int pasteDelayMs = 0;        // entre linhas (TER-13)
    bool logOutput = false;      // TER-11
    bool monitor = false;        // MON-01

    // Arquivos
    bool filesPanel = true;
    bool filesOnly = false;

    // X11
    bool x11 = false;
    bool x11Trusted = false;

    // Só na execução, nunca gravado: comando de transporte do
    // ~/.ssh/config, aceito pelo usuário nesta conexão (SSH-07).
    std::string proxyCommand;

    // Cofre de senhas (LST-10): "ssh://usuario@servidor:porta".
    [[nodiscard]] std::string targetKey() const;
    [[nodiscard]] std::string address() const { return formatSshAddress({}, host, port); }
    [[nodiscard]] std::string displayName() const { return name.empty() ? address() : name; }
    [[nodiscard]] std::vector<std::string> validate() const;
};

// As chaves conhecidas vão para 'base', que guarda o resto do arquivo.
[[nodiscard]] ConfRecord profileToRecord(const SshProfile& profile, ConfRecord base = {});
[[nodiscard]] SshProfile profileFromRecord(const ConfRecord& record);

// ~/.config/zenor-remote-desktop/ssh/*.conf: uma conexão por arquivo (LST-04).
class SshProfileStore {
  public:
    struct Saved {
        SshProfile profile;
        ConfRecord record;
        std::filesystem::path file;
    };

    explicit SshProfileStore(std::filesystem::path directory = {});

    [[nodiscard]] std::vector<Saved> listAll() const; // por grupo e nome
    [[nodiscard]] std::optional<Saved> find(const std::string& name) const;
    // Cria ou substitui pelo nome; 'previousName' = renomear.
    bool save(const SshProfile& profile, const std::string& previousName = {});
    bool remove(const std::string& name);
    [[nodiscard]] std::string uniqueName(const std::string& wanted) const;

    // Todas num arquivo só, sem senhas (LST-06).
    [[nodiscard]] std::string exportAll() const;
    [[nodiscard]] static std::vector<SshProfile> parseExport(std::string_view text);

  private:
    std::filesystem::path dir_;
};

// Texto entre aspas simples para o shell do servidor.
[[nodiscard]] std::string shellQuote(std::string_view text);

// O comando que abre o terminal dentro do tmux (SSH-19): soquete e
// configuração próprios do Zenor; sem tmux, o shell normal.
[[nodiscard]] std::string persistentShellCommand(const std::string& sessionId);
[[nodiscard]] std::string persistentKillCommand(const std::string& sessionId);
[[nodiscard]] std::string persistentListCommand();
// Só letras, números, "-" e "_".
[[nodiscard]] bool validPersistentId(std::string_view id);

} // namespace zenor::ssh
