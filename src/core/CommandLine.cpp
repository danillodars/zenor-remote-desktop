#include "core/CommandLine.h"

#include "core/RdpFile.h"

#include <charconv>
#include <string_view>

namespace zenor::core {

namespace {

bool parseDimension(std::string_view text, std::uint32_t& out) {
    std::uint32_t v = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (ec != std::errc() || ptr != text.data() + text.size() || v < 200 || v > 8192)
        return false;
    out = v;
    return true;
}

// Separa "/nome:valor", "-nome:valor", "--nome=valor" e "--nome valor".
struct Option {
    std::string name;
    std::string value;
    bool hasValue = false;
};

std::optional<Option> splitOption(std::string_view arg) {
    if (arg.size() < 2)
        return std::nullopt;
    std::size_t start = 0;
    if (arg.rfind("--", 0) == 0)
        start = 2;
    else if (arg.front() == '/' || arg.front() == '-')
        start = 1;
    else
        return std::nullopt;
    // Caminho absoluto Unix ("/home/x/a.rdp") não é opção: tem outra barra.
    if (arg.front() == '/' && arg.find('/', 1) != std::string_view::npos)
        return std::nullopt;
    Option opt;
    const std::string_view body = arg.substr(start);
    const auto sep = body.find_first_of(":=");
    if (sep == std::string_view::npos) {
        opt.name = std::string(body);
    } else {
        opt.name = std::string(body.substr(0, sep));
        opt.value = std::string(body.substr(sep + 1));
        opt.hasValue = true;
    }
    return opt;
}

bool is(const Option& opt, std::string_view name) {
    return text::equalsIgnoreAsciiCase(opt.name, name);
}

} // namespace

CommandLineOptions parseCommandLine(const std::vector<std::string>& args) {
    CommandLineOptions o;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (text::equalsIgnoreAsciiCase(std::string_view(arg).substr(0, 6), "ssh://")) {
            if (o.sshLink.empty())
                o.sshLink = arg;
            continue;
        }
        const auto opt = splitOption(arg);
        if (!opt) {
            if (o.connectionFile.empty())
                o.connectionFile = arg;
            else
                o.errors.push_back("arquivo extra ignorado: " + arg);
            continue;
        }
        // Valor obrigatório: "/v:x" ou "--v x".
        const auto valueOf = [&](std::string& out) {
            if (opt->hasValue) {
                out = opt->value;
                return !out.empty();
            }
            if (i + 1 < args.size()) {
                out = args[++i];
                return !out.empty();
            }
            return false;
        };

        if (is(*opt, "v")) {
            if (!valueOf(o.server))
                o.errors.emplace_back("/v exige o nome do computador");
        } else if (is(*opt, "ssh")) {
            if (!valueOf(o.ssh))
                o.errors.emplace_back("/ssh exige usuario@servidor");
        } else if (is(*opt, "g")) {
            if (!valueOf(o.gateway))
                o.errors.emplace_back("/g exige o nome do gateway");
        } else if (is(*opt, "admin") || is(*opt, "console")) {
            o.admin = true;
        } else if (is(*opt, "f") || is(*opt, "fullscreen")) {
            o.fullscreen = true;
        } else if (is(*opt, "w") || is(*opt, "h")) {
            std::string value;
            std::uint32_t& target = is(*opt, "w") ? o.width : o.height;
            if (!valueOf(value) || !parseDimension(value, target))
                o.errors.push_back("/" + opt->name + " exige um número entre 200 e 8192");
        } else if (is(*opt, "public")) {
            o.publicMode = true;
        } else if (is(*opt, "span")) {
            o.span = true;
        } else if (is(*opt, "multimon")) {
            o.multimon = true;
        } else if (is(*opt, "l")) {
            o.listMonitors = true;
        } else if (is(*opt, "prompt")) {
            o.prompt = true;
        } else if (is(*opt, "restrictedAdmin")) {
            o.restrictedAdmin = true;
            o.admin = true; // como no mstsc: implica /admin
        } else if (is(*opt, "remoteGuard")) {
            o.remoteGuard = true;
        } else if (is(*opt, "log")) {
            o.diagnosticLog = true;
        } else if (is(*opt, "edit")) {
            if (!valueOf(o.editFile))
                o.errors.emplace_back("/edit exige um arquivo .rdp");
        } else if (is(*opt, "?") || is(*opt, "help") || is(*opt, "h?")) {
            o.help = true;
        } else {
            o.errors.push_back("opção desconhecida: " + arg);
        }
    }
    if (!o.gateway.empty() && o.server.empty())
        o.errors.emplace_back("/g só vale junto de /v (ignorado)");
    if ((o.width == 0) != (o.height == 0))
        o.errors.emplace_back("/w e /h devem ser usados juntos");
    return o;
}

std::string commandLineUsage() {
    return "Uso: zenor-remote-desktop [arquivo.rdp] [/v:<computador[:porta]>] [/g:<gateway>]\n"
           "                            [/admin] [/f[ullscreen]] [/w:<largura> /h:<altura>]\n"
           "                            [/public] [/span] [/multimon] [/l] [/prompt]\n"
           "                            [/restrictedAdmin] [/remoteGuard] [/log]\n"
           "       zenor-remote-desktop /ssh:<usuario@servidor[:porta]>\n"
           "       zenor-remote-desktop ssh://usuario@servidor[:porta]\n"
           "       zenor-remote-desktop /edit <arquivo.rdp>\n"
           "\n"
           "  arquivo.rdp        Conecta usando o arquivo .rdp.\n"
           "  /v:computador      Computador de destino (com porta opcional).\n"
           "  /ssh:usuario@servidor\n"
           "                     Abre um terminal SSH no servidor (com porta opcional).\n"
           "  ssh://...          O mesmo, para links: pede confirmação antes de conectar.\n"
           "  /g:gateway         Servidor de Gateway (só junto de /v).\n"
           "  /admin             Conecta à sessão de administração do servidor.\n"
           "  /f, /fullscreen    Inicia em tela inteira.\n"
           "  /w:largura /h:altura\n"
           "                     Tamanho da área de trabalho remota (200 a 8192).\n"
           "  /public            Modo público: não usa senhas salvas, cache em disco nem\n"
           "                     histórico.\n"
           "  /span              Um único desktop atravessando os monitores.\n"
           "  /multimon          Replica o layout de monitores deste computador.\n"
           "  /l                 Lista os monitores e seus identificadores.\n"
           "  /prompt            Sempre pede as credenciais.\n"
           "  /restrictedAdmin   Não envia as credenciais ao computador remoto (implica /admin).\n"
           "  /remoteGuard       Protege as credenciais com o Remote Credential Guard.\n"
           "  /log               Grava o log de diagnóstico nesta execução, em\n"
           "                     ~/.cache/zenor-remote-desktop/logs (sem senhas).\n"
           "  /edit arquivo.rdp  Abre o arquivo para edição, sem conectar.\n"
           "  /?                 Mostra esta ajuda.\n"
           "\n"
           "Também aceita -opção e --opção=valor.\n";
}

} // namespace zenor::core
