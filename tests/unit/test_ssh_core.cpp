// Formatos e regras do SSH sem rede: endereços, arquivos de conexão,
// known_hosts, ~/.ssh/config, importadores e utilidades (PRD SSH).
#include "core/Paths.h"
#include "ssh/Importers.h"
#include "ssh/KnownHosts.h"
#include "ssh/SavedItems.h"
#include "ssh/SshConfig.h"
#include "ssh/SshProfile.h"
#include "ssh/Toolbox.h"
#include "ztest.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <unistd.h>

using namespace zenor::ssh;
namespace fs = std::filesystem;

static fs::path tempDir() {
    static const fs::path dir = [] {
        std::string t = (fs::temp_directory_path() / "zenor-ssh-XXXXXX").string();
        return fs::path(::mkdtemp(t.data()));
    }();
    return dir;
}

// Saída de um comando do /bin/sh, para provar as aspas com um shell real.
static std::string shell(const std::string& command) {
    std::string out;
    FILE* p = ::popen(command.c_str(), "r");
    char buffer[512];
    while (p != nullptr && std::fgets(buffer, sizeof buffer, p) != nullptr)
        out += buffer;
    if (p != nullptr)
        ::pclose(p);
    return out;
}

ZTEST(enderecos) {
    const auto a = parseExplicitSsh("ssh://ana@servidor:2222");
    ZCHECK(a && a->user == "ana" && a->host == "servidor" && a->port == 2222);
    const auto b = parseExplicitSsh("ssh ana@10.0.0.1 -p 23");
    ZCHECK(b && b->host == "10.0.0.1" && b->port == 23);
    const auto c = parseSshAddress("ana@[2001:db8::1]:22");
    ZCHECK(c && c->host == "2001:db8::1" && c->port == 22);
    ZCHECK(!parseSshAddress("-oProxyCommand=rm"));
    ZCHECK(!parseSshAddress("a@-x"));
    ZCHECK(!parseSshAddress("ser vidor"));
    ZCHECK(!parseSshAddress("h:99999"));
    // Um link não traz comando nem opções (LST-07).
    ZCHECK(!parseExplicitSsh("ssh://ana@h/;rm -rf"));
    ZCHECK(!parseExplicitSsh("ssh ana@h ls"));
    ZCHECK(!parseExplicitSsh("ssh ana@h -oProxyCommand=x"));
    ZCHECK(looksLikeSsh("ssh://h") && !looksLikeSsh("servidor"));
    ZCHECK_EQ(formatSshAddress("ana", "2001:db8::1", 2222), std::string("ana@[2001:db8::1]:2222"));
}

ZTEST(conexoes_salvas) {
    const SshProfileStore store(tempDir() / "ssh");
    SshProfileStore s = store;
    SshProfile p;
    p.name = "Banco / produção";
    p.group = "Clientes/Norte";
    p.host = "10.1.1.1";
    p.username = "ana";
    p.production = true;
    p.jumps = {"Bastião", "x@y:23"};
    p.environment = {"A=1", "B=2"};
    p.proxyCommand = "nunca gravado";
    ZCHECK(s.save(p));
    auto saved = s.find(p.name);
    ZCHECK(saved && saved->profile.jumps == p.jumps && saved->profile.production &&
           saved->profile.environment == p.environment && saved->profile.group == p.group);
    ZCHECK(saved && saved->profile.proxyCommand.empty());
    ZCHECK(saved && saved->record.toText().find("nunca gravado") == std::string::npos);
    ZCHECK((fs::status(saved->file).permissions() & fs::perms::all) ==
           (fs::perms::owner_read | fs::perms::owner_write));
    // Chave desconhecida (versão futura) continua no arquivo.
    auto bytes = *zenor::core::readWholeFile(saved->file) + "futuro=sim\n";
    ZCHECK(zenor::core::writeFileAtomically(saved->file, bytes));
    p.host = "10.1.1.2";
    ZCHECK(s.save(p));
    ZCHECK(s.find(p.name)->record.get("futuro") == "sim");
    auto renamed = p;
    renamed.name = "Novo";
    ZCHECK(s.save(renamed, p.name));
    ZCHECK(!s.find(p.name) && s.find("Novo"));
    ZCHECK_EQ(s.listAll().size(), std::size_t{1});
    ZCHECK_EQ(s.uniqueName("Novo"), std::string("Novo (2)"));
    const auto exported = SshProfileStore::parseExport(s.exportAll());
    ZCHECK(exported.size() == 1 && exported[0].host == "10.1.1.2");
    ZCHECK(s.remove("Novo") && s.listAll().empty());
    ZCHECK_EQ(p.targetKey(), std::string("ssh://ana@10.1.1.2:22"));
    SshProfile bad;
    ZCHECK(!bad.validate().empty());
}

static const std::string kKeyA = "AAAAC3NzaC1lZDI1NTE5AAAAIJdD7y3aLq454yWBdwLWbieU1ebz9/cu7/QEXn9OIeZJ";
static const std::string kKeyB = "AAAAC3NzaC1lZDI1NTE5AAAAIOMqqnkVzrm0SdG6UOoqKLsabgH5C9okWi0dh2l9GKJl";

ZTEST(servidores_conhecidos) {
    const auto file = tempDir() / "kh" / "known_hosts";
    const auto global = tempDir() / "global";
    ZCHECK(zenor::core::writeFileAtomically(global, "@revoked * ssh-ed25519 " + kKeyB + "\n"));
    KnownHosts k(file, {global});
    ZCHECK(k.check("srv", 22, "ssh-ed25519", kKeyA).verdict == HostKeyVerdict::Unknown);
    ZCHECK(k.add("srv", 22, "ssh-ed25519", kKeyA));
    ZCHECK(k.add("srv", 2222, "ssh-ed25519", kKeyA));
    ZCHECK(k.check("srv", 22, "ssh-ed25519", kKeyA).verdict == HostKeyVerdict::Trusted);
    ZCHECK(k.check("SRV", 22, "ssh-ed25519", kKeyA).verdict == HostKeyVerdict::Trusted);
    ZCHECK(k.check("outro", 22, "ssh-ed25519", kKeyA).verdict == HostKeyVerdict::Unknown);
    ZCHECK(k.check("srv", 22, "ssh-ed25519", kKeyB).verdict == HostKeyVerdict::Revoked);
    // Outra chave, ou outro tipo de chave, para um servidor conhecido: troca.
    KnownHosts semGlobal(file, {tempDir() / "nada"});
    const auto changed = semGlobal.check("srv", 22, "ssh-ed25519", kKeyB);
    ZCHECK(changed.verdict == HostKeyVerdict::Changed);
    ZCHECK_EQ(changed.knownFingerprints.size(), std::size_t{1});
    ZCHECK(changed.knownFingerprints[0].rfind("SHA256:", 0) == 0);
    ZCHECK(semGlobal.check("srv", 22, "ssh-rsa", "AAAA").verdict == HostKeyVerdict::Changed);
    ZCHECK(semGlobal.replace("srv", 22, "ssh-ed25519", kKeyB));
    ZCHECK(semGlobal.check("srv", 22, "ssh-ed25519", kKeyB).verdict == HostKeyVerdict::Trusted);
    ZCHECK(semGlobal.check("srv", 22, "ssh-ed25519", kKeyA).verdict == HostKeyVerdict::Changed);
    ZCHECK(semGlobal.check("srv", 2222, "ssh-ed25519", kKeyA).verdict == HostKeyVerdict::Trusted);
    const auto entries = semGlobal.entries();
    ZCHECK_EQ(entries.size(), std::size_t{2});
    ZCHECK(semGlobal.removeLine(entries[0].line));
    ZCHECK_EQ(semGlobal.entries().size(), std::size_t{1});
}

ZTEST(known_hosts_com_hash_e_padroes) {
    // Linha gerada pelo ssh-keygen -H para "servidor.teste".
    const std::string salt = "F1E1KeoE/eEWhi10WpGv4OdiO6Y=";
    const std::string mac = base64Encode(hmacSha1(base64Decode(salt), "servidor.teste"));
    const auto file = tempDir() / "kh2";
    ZCHECK(zenor::core::writeFileAtomically(file, "|1|" + salt + "|" + mac + " ssh-ed25519 " + kKeyA +
                                                      "\n# comentário\n*.interno,!x.interno ssh-ed25519 " +
                                                      kKeyB + "\n"));
    KnownHosts k(file, {tempDir() / "nada"});
    ZCHECK(k.check("servidor.teste", 22, "ssh-ed25519", kKeyA).verdict == HostKeyVerdict::Trusted);
    ZCHECK(k.check("a.interno", 22, "ssh-ed25519", kKeyB).verdict == HostKeyVerdict::Trusted);
    ZCHECK(k.check("x.interno", 22, "ssh-ed25519", kKeyB).verdict == HostKeyVerdict::Unknown);
    // Vetor do RFC 2202.
    const auto digest = hmacSha1("Jefe", "what do ya want for nothing?");
    ZCHECK_EQ(base64Encode(digest), std::string("7/zfauXrL6LSdBbV8YTfnCWafHk="));
}

ZTEST(ssh_config) {
    const auto c = SshConfig::parse("Host banco b2\n  HostName 10.0.0.9\n  User ana\n  Port 2201\n"
                                    "  ProxyJump bastiao\n  IdentityFile ~/.ssh/banco\n  HostKeyAlias z\n"
                                    "Host *\n  ServerAliveInterval 30\n  User padrao\n"
                                    "Match exec \"touch /tmp/nao\"\n  User mau\n");
    const auto h = c.lookup("banco");
    ZCHECK(h.matched && h.hostName == "10.0.0.9" && h.user == "ana" && h.port == 2201 &&
           h.proxyJump == "bastiao");
    ZCHECK(h.serverAliveInterval && *h.serverAliveInterval == 30);
    ZCHECK(!h.ignored.empty());
    const auto o = c.lookup("outro");
    ZCHECK(!o.matched && o.user == "padrao");
    ZCHECK_EQ(c.aliases().size(), std::size_t{2});
    const auto imported = importSshConfig(c);
    ZCHECK(imported.size() == 2 && imported[0].profile.jumps.size() == 1);
}

ZTEST(importar_mobaxterm) {
    const std::string text =
        "[Bookmarks]\r\nSubRep=\r\nImgNum=42\r\n"
        "Servidor web=#109#0%10.0.0.5%22%ana%%-1%-1%%%22%%0%0%0%C:\\chave.ppk%%-1%0%0%0%%1080%%0%0%1#"
        "MobaFont%10%0#0# #-1\r\n"
        "[Bookmarks_1]\r\nSubRep=Clientes\\Norte\r\nImgNum=41\r\n"
        "Janelas=#91#4%srv-win%3389%[Administrador]%0%0#MobaFont#0#\r\n"
        "Roteador=#98#1%10.0.0.1%23%%#MobaFont#0#\r\n";
    const auto list = importConnections(text);
    ZCHECK_EQ(list.size(), std::size_t{3});
    ZCHECK(list[0].kind == ImportedConnection::Kind::Ssh && list[0].profile.host == "10.0.0.5" &&
           list[0].profile.username == "ana");
    ZCHECK(std::find(list[0].notes.begin(), list[0].notes.end(), "key") != list[0].notes.end());
    ZCHECK(list[1].kind == ImportedConnection::Kind::Rdp && list[1].profile.group == "Clientes/Norte");
    ZCHECK(list[2].kind == ImportedConnection::Kind::Unsupported && list[2].sourceType == "Telnet");
}

ZTEST(importar_putty) {
    const std::string reg =
        "Windows Registry Editor Version 5.00\r\n\r\n"
        "[HKEY_CURRENT_USER\\Software\\SimonTatham\\PuTTY\\Sessions\\Meu%20servidor]\r\n"
        "\"HostName\"=\"ana@10.2.2.2\"\r\n\"PortNumber\"=dword:0000089d\r\n\"Protocol\"=\"ssh\"\r\n";
    const auto list = importConnections(reg);
    ZCHECK(list.size() == 1 && list[0].profile.name == "Meu servidor" && list[0].profile.port == 2205 &&
           list[0].profile.username == "ana" && list[0].profile.host == "10.2.2.2");
}

ZTEST(colar) {
    const auto p = sanitizePaste("ls\x1b[201~\r\nrm\n\x03x\xC2\x9By");
    ZCHECK_EQ(p.text, std::string("ls[201~\rrm\rxy"));
    ZCHECK(p.changed && p.lines == 3);
    ZCHECK_EQ(sanitizePaste("um\ttexto").lines, 1);
    ZCHECK_EQ(sanitizePaste("ls\n").lines, 2); // a quebra no fim executa
}

ZTEST(comandos_com_campos) {
    const std::string text = "systemctl {a\xC3\xA7\xC3\xA3o:status|restart} {servi\xC3\xA7o=nginx} \"{msg}\" "
                             "'{!senha}' ${HOME} {{x}}";
    const auto f = snippetFields(text);
    ZCHECK_EQ(f.size(), std::size_t{4});
    ZCHECK(f[0].options.size() == 2 && f[1].defaultValue == "nginx" && f[3].secret);
    ZCHECK_EQ(expandSnippet("echo {a=b} ${HOME} {{x}}", {}), std::string("echo b ${HOME} {x}"));
    // Nenhum valor escapa das aspas, qualquer que seja a posição do campo.
    const std::string evil = "x'; echo MAU; \"`echo MAU`$(echo MAU)\\\n echo MAU #!";
    for (const std::string& place : {std::string("printf %s {v}"), std::string("printf %s \"{v}\""),
                                     std::string("printf %s '{v}'"), std::string("printf %s a\"b\"{v}")}) {
        const auto out = shell(expandSnippet(place, {{"v", evil}}));
        ZCHECK(out.find("x'; echo MAU; \"`echo MAU`$(echo MAU)\\ echo MAU #!") != std::string::npos);
    }
    ZCHECK_EQ(shell(expandSnippet("printf '[%s]' {v}", {{"v", ""}})), std::string("[]"));
}

ZTEST(monitor_e_portas_deste_computador) {
    // O comando real, com o laço cortado depois da primeira amostra.
    const std::string out = shell(monitorCommand(1) + " | head -c 4000 | sed '/zenor-fim/q'");
    const auto s = parseMonitorBlock(out.substr(0, out.find(kMonitorEnd)));
    ZCHECK(s && s->cpuTotal > 0 && s->memoryTotalKb > 0 && s->memoryUsedKb > 0 && s->diskTotalKb > 0 &&
           s->uptimeSeconds > 0);
    ZCHECK(!parseMonitorBlock("sh: /proc/stat: not found\n"));
    const auto ports = parseListeningPorts(
        "LISTEN 0 4096 127.0.0.1:5432 0.0.0.0:* users:((\"postgres\",pid=1,fd=5))\n"
        "LISTEN 0 128 0.0.0.0:22 0.0.0.0:*\nLISTEN 0 128 [::]:22 [::]:*\nLISTEN 0 5 127.0.0.53%lo:53 "
        "0.0.0.0:*\n"
        "LISTEN 0 5 *:8080 *:*\n"
        "   0: 0100007F:0277 00000000:0000 0A 00000000:00000000 00:00000000 00000000 0 0 1 1 0\n"
        "   1: 0100007F:1111 0200007F:0050 01 00000000:00000000 00:00000000 00000000 0 0 1 1 0\n");
    ZCHECK_EQ(ports.size(), std::size_t{5});
    ZCHECK(ports[0].port == 22 && ports[0].address == "0.0.0.0" && tunnelTargetFor(ports[0]) == "127.0.0.1");
    ZCHECK(ports[1].port == 53 && tunnelTargetFor(ports[1]) == "127.0.0.53");
    ZCHECK(ports[2].port == 631 && ports[2].address == "127.0.0.1");
    ZCHECK(ports[3].program == "postgres");
    ZCHECK_EQ(webSchemeFor(8443), std::string("https"));
}

ZTEST(instalar_chave_publica) {
    const auto home = tempDir() / "casa";
    fs::create_directories(home / ".ssh");
    ZCHECK(
        zenor::core::writeFileAtomically(home / ".ssh" / "authorized_keys", "ssh-rsa AAAA antiga")); // sem \n
    const std::string line = "ssh-ed25519 " + kKeyA + " ana's key";
    const std::string run = "HOME=" + shellQuote(home.string()) + " " + installKeyCommand(line);
    (void)shell(run);
    (void)shell(run); // não repete
    ZCHECK_EQ(*zenor::core::readWholeFile(home / ".ssh" / "authorized_keys"),
              "ssh-rsa AAAA antiga\n" + line + "\n");
}

ZTEST(integracao_com_o_shell) {
    // O bash real aceita o comando e passa a informar a pasta e o resultado.
    if (shell("command -v bash").empty())
        return;
    const std::string script = "cd /tmp; false; eval \"$PROMPT_COMMAND\"";
    const auto out =
        shell("TERM=dumb bash --norc -c " + shellQuote(shellIntegrationCommand("bash") + "; " + script));
    ZCHECK(out.find("\x1b]133;D;1\x07") != std::string::npos);
    ZCHECK(out.find("/tmp\x07") != std::string::npos);
    ZCHECK(shellIntegrationCommand("tcsh").empty());
}

ZTEST(sessao_persistente) {
    ZCHECK(validPersistentId("zenor-a_1") && !validPersistentId("a;b") && !validPersistentId(""));
    ZCHECK(persistentShellCommand("a b").empty());
    ZCHECK_EQ(persistentKillCommand("x'"), std::string("true"));
    ZCHECK_EQ(shell("printf %s " + shellQuote("a'b\"c $d")), std::string("a'b\"c $d"));
}

ZTEST(itens_salvos) {
    const auto file = tempDir() / "tunnels.conf";
    SavedTunnel t;
    t.name = "Banco";
    t.connection = "servidor01";
    t.listenPort = 5433;
    t.targetHost = "banco";
    t.targetPort = 5432;
    t.start = TunnelStart::WithSession;
    ZCHECK(t.problem().empty() && !t.exposed());
    ZCHECK(saveTunnels({t}, file));
    ZCHECK(loadTunnels(file) == std::vector<SavedTunnel>{t});
    t.bindAddress = "0.0.0.0";
    ZCHECK(t.exposed());
    t.targetHost = "-oX";
    ZCHECK_EQ(t.problem(), std::string("target"));
    t.kind = 2;
    ZCHECK(t.problem().empty());

    // O que uma versão mais nova gravou continua no arquivo.
    const auto commands = tempDir() / "commands.conf";
    ZCHECK(zenor::core::writeFileAtomically(commands, "[A]\ncommand=ls\nfuturo=1\n"));
    auto list = loadCommands(commands);
    ZCHECK_EQ(list.size(), std::size_t{1});
    list[0].command = " echo 'a\\b'\nuptime ";
    ZCHECK(saveCommands(list, commands));
    ZCHECK(loadCommands(commands) == list);
    ZCHECK(zenor::core::readWholeFile(commands)->find("futuro=1") != std::string::npos);

    ZCHECK(groupCovers({"Clientes"}, "Clientes/Norte") && groupCovers({"Clientes"}, "Clientes"));
    ZCHECK(!groupCovers({"Clientes"}, "Clientes2") && !groupCovers({"", "A/B"}, "A"));
}

ZTEST(macros) {
    const std::string text = "ls <<a> | x<Enter><Ctrl+C><Shift+Tab><F5><Ctrl+Alt+Up><b>";
    const auto steps = macroFromText(text);
    ZCHECK_EQ(steps.size(), std::size_t{7});
    ZCHECK_EQ(steps[0].text, std::string("ls <a> | x"));
    ZCHECK(steps[2].key == "C" && steps[2].modifiers == 4);
    ZCHECK(steps[5].key == "Up" && steps[5].modifiers == 6);
    ZCHECK_EQ(steps[6].text, std::string("<b>"));
    ZCHECK(macroFromText(macroToText(steps)) == steps);
    ZCHECK_EQ(macroToText(macroFromText("a\nb")), std::string("a<Enter>b"));
    const auto file = tempDir() / "macros.conf";
    const std::vector<SavedMacro> macros = {{"Entrar", "sudo -i<Enter>\n", "Ctrl+Alt+1"}};
    ZCHECK(saveMacros(macros, file));
    ZCHECK(loadMacros(file) == macros);
}

int main() {
    const int rc = ztest::runAll();
    fs::remove_all(tempDir());
    return rc;
}
