#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace zenor::core {

// Como a janela da sessão é apresentada ("screen mode id" do MSTSC).
enum class ScreenMode : std::uint8_t {
    Window = 1,
    Fullscreen = 2,
};

// Destino do áudio remoto ("audiomode" do MSTSC).
enum class AudioMode : std::uint8_t {
    PlayLocal = 0,
    PlayRemote = 1,
    DoNotPlay = 2,
};

// "Aplicar combinações de teclas do Windows" ("keyboardhook" do MSTSC):
// para onde vão Alt+Tab, a tecla Windows e similares.
enum class KeyboardHook : std::uint8_t {
    Local = 0,          // Neste computador
    Remote = 1,         // No computador remoto (sempre que a sessão tem foco)
    FullscreenOnly = 2, // Somente ao usar a tela inteira (padrão do MSTSC)
};

// Velocidade da conexão ("connection type" do MSTSC).
enum class ConnectionType : std::uint8_t {
    Modem = 1,
    BroadbandLow = 2,
    Satellite = 3,
    BroadbandHigh = 4,
    Wan = 5,
    Lan = 6,
    AutoDetect = 7,
};

// As seis opções de "Permitir o seguinte" da aba Experiência, na convenção
// das chaves .rdp (algumas são "disable ...").
struct ExperienceFlags {
    bool disableWallpaper = false;
    bool allowFontSmoothing = true;
    bool allowDesktopComposition = true;
    bool disableFullWindowDrag = false;
    bool disableMenuAnims = false;
    bool disableThemes = false;

    bool operator==(const ExperienceFlags&) const = default;
};

// Predefinição que o MSTSC aplica ao escolher a velocidade da conexão.
// Detecção automática (7) equivale a "tudo permitido": quem decide é a
// detecção de rede negociada com o servidor.
[[nodiscard]] ExperienceFlags experiencePreset(std::uint32_t connectionType);

// Perfil completo de conexão. Espelha as opções do MSTSC (mesmos nomes de
// conceito e os mesmos padrões; desvios documentados no PRD, seção 9) e
// acrescenta preferências próprias, gravadas com o prefixo "zenor".
// Nunca contém senha: credenciais ficam no cofre do sistema.
struct ConnectionProfile {
    // Identificação do favorito (vazio em conexões rápidas).
    std::string name;
    std::string group;

    // Geral
    std::string host;
    std::uint16_t port = 3389;
    std::string username;               // como digitado: "usuario", "DOMINIO\\usuario" ou "usuario@dominio"
    std::string domain;                 // chave "domain" (opcional; o MSTSC prefere DOMINIO\usuario)
    bool promptForCredentials = false;  // "Sempre solicitar credenciais"
    bool administrativeSession = false; // /admin

    // Exibição
    ScreenMode screenMode = ScreenMode::Fullscreen;
    std::uint32_t desktopWidth = 0; // 0 = tamanho do monitor
    std::uint32_t desktopHeight = 0;
    std::int32_t desktopSizeId = -1; // "desktop size id" (0..4); -1 = ausente
    std::uint32_t colorDepth = 32;
    bool useMultimon = false;
    std::vector<std::uint32_t> selectedMonitors; // vazio = todos
    bool spanMonitors = false;                   // /span
    bool singleMonInWindowedMode = false;
    bool smartSizing = false;
    bool dynamicResolution = true;
    bool displayConnectionBar = true;
    bool pinConnectionBar = true;
    std::string winPosStr; // posição da janela (preservada)

    // Recursos locais
    AudioMode audioMode = AudioMode::PlayLocal;
    bool audioCapture = false;
    KeyboardHook keyboardHook = KeyboardHook::FullscreenOnly;
    bool redirectClipboard = true;
    bool redirectPrinters = false;   // desvio: o MSTSC liga por padrão
    bool redirectSmartcards = false; // desvio: o MSTSC liga por padrão
    bool redirectComPorts = false;
    bool redirectWebAuthn = true;
    // Unidades: caminhos escolhidos um a um, "%" (pasta pessoal), "*" (todas
    // as unidades, inclusive as conectadas depois) e "DynamicDrives" (só as
    // conectadas depois). A raiz do sistema nunca é aceita.
    std::vector<std::string> redirectedDrives;
    std::string cameraStoreDirect;    // câmeras ("*" = todas)
    std::string deviceStoreDirect;    // MTP/PTP (sem suporte no FreeRDP; preservado)
    std::string usbDeviceStoreDirect; // USB ("*" = todos)

    // Experiência
    std::uint32_t connectionType = static_cast<std::uint32_t>(ConnectionType::AutoDetect);
    bool disableWallpaper = false;
    bool allowFontSmoothing = true;
    bool allowDesktopComposition = true;
    bool disableFullWindowDrag = false;
    bool disableMenuAnims = false;
    bool disableThemes = false;
    bool bitmapCache = true;
    bool compression = true;
    bool autoDetectNetwork = true;   // networkautodetect
    bool autoDetectBandwidth = true; // bandwidthautodetect
    bool autoReconnect = true;
    std::uint32_t autoReconnectMaxRetries = 20;

    // Segurança / autenticação
    bool enableNla = true;                 // enablecredsspsupport
    std::uint32_t authenticationLevel = 2; // 0 conectar sem avisar, 1 não conectar, 2 avisar, 3 sem requisito
    bool negotiateSecurityLayer = true;    // 0 = só a segurança RDP antiga
    bool allowLegacyRdpSecurity = false;   // Zenor: segurança RDP sem TLS (desligada por padrão)
    bool restrictedAdmin = false;          // /restrictedAdmin
    bool remoteCredentialGuard = false;    // /remoteGuard

    // RD Gateway
    std::string sshServer; // nome da conexão SSH por onde passar; vazio = direto
    std::string gatewayHost;
    std::uint32_t gatewayUsageMethod = 4; // 0 nunca, 1 sempre, 2 se a direta falhar, 3 padrão, 4 não usar
    std::uint32_t gatewayCredentialsSource = 4;
    bool gatewayProfileUsageMethod = false; // 0 = configurações padrão, 1 = explícitas
    bool promptCredentialOnce = false;      // mesmas credenciais no gateway e no computador

    // Farm RDS: cookie de balanceamento.
    std::string loadBalanceInfo;

    // Programas / RemoteApp
    std::string alternateShell;
    std::string shellWorkingDirectory;
    bool remoteApplicationMode = false;
    std::string remoteApplicationProgram;
    std::string remoteApplicationName;
    std::string remoteApplicationCmdline;
    std::string remoteApplicationFile;

    // Preferências Zenor
    bool fileDropEnabled = true; // arrastar arquivos para a sessão (pasta de transferência)

    // Definidos em tempo de execução; nunca gravados.
    std::string transferStagingPath;
    bool publicMode = false; // /public: sem senhas, cache em disco nem histórico

    // Chave estável para cofre de credenciais e política de certificado.
    [[nodiscard]] std::string targetKey() const;

    // O gateway entra na conexão? (gatewayusagemethod 1 ou 2, com servidor)
    [[nodiscard]] bool gatewayInUse() const;
    // "Ignorar o servidor de Gateway para endereços locais" (método 2).
    [[nodiscard]] bool gatewayBypassLocal() const;

    // RemoteApp com alias publicado ("||app") só funciona com RAIL.
    [[nodiscard]] bool remoteAppNeedsRail() const;

    [[nodiscard]] ExperienceFlags experience() const;
    void setExperience(const ExperienceFlags& flags);

    // Validação mínima antes de conectar; retorna mensagens de problema (vazio = ok).
    [[nodiscard]] std::vector<std::string> validate() const;
};

} // namespace zenor::core
