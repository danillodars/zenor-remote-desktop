#include "core/ConnectionProfile.h"

#include <algorithm>
#include <cctype>

namespace zenor::core {

ExperienceFlags experiencePreset(std::uint32_t connectionType) {
    // Predefinições da aba Experiência do MSTSC ("Escolha a velocidade da
    // conexão para otimizar o desempenho"):
    //  Modem: só cache de bitmaps.
    //  Banda larga de baixa velocidade: + estilos visuais.
    //  Satélite: + composição da área de trabalho.
    //  Banda larga de alta velocidade: + conteúdo da janela ao arrastar e
    //  animações de menus e janelas.
    //  WAN, LAN e detecção automática: tudo.
    ExperienceFlags f;
    switch (static_cast<ConnectionType>(connectionType)) {
    case ConnectionType::Modem:
        f = {true, false, false, true, true, true};
        break;
    case ConnectionType::BroadbandLow:
        f = {true, false, false, true, true, false};
        break;
    case ConnectionType::Satellite:
        f = {true, false, true, true, true, false};
        break;
    case ConnectionType::BroadbandHigh:
        f = {true, false, true, false, false, false};
        break;
    case ConnectionType::Wan:
    case ConnectionType::Lan:
    case ConnectionType::AutoDetect:
    default:
        f = {false, true, true, false, false, false};
        break;
    }
    return f;
}

std::string ConnectionProfile::targetKey() const {
    std::string key = host;
    std::transform(key.begin(), key.end(), key.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    key += ':';
    key += std::to_string(port);
    return key;
}

bool ConnectionProfile::gatewayInUse() const {
    return !gatewayHost.empty() && (gatewayUsageMethod == 1 || gatewayUsageMethod == 2);
}

bool ConnectionProfile::gatewayBypassLocal() const {
    return gatewayInUse() && gatewayUsageMethod == 2;
}

bool ConnectionProfile::remoteAppNeedsRail() const {
    return remoteApplicationMode && remoteApplicationProgram.rfind("||", 0) == 0;
}

ExperienceFlags ConnectionProfile::experience() const {
    return {disableWallpaper,      allowFontSmoothing, allowDesktopComposition,
            disableFullWindowDrag, disableMenuAnims,   disableThemes};
}

void ConnectionProfile::setExperience(const ExperienceFlags& flags) {
    disableWallpaper = flags.disableWallpaper;
    allowFontSmoothing = flags.allowFontSmoothing;
    allowDesktopComposition = flags.allowDesktopComposition;
    disableFullWindowDrag = flags.disableFullWindowDrag;
    disableMenuAnims = flags.disableMenuAnims;
    disableThemes = flags.disableThemes;
}

std::vector<std::string> ConnectionProfile::validate() const {
    std::vector<std::string> problems;
    if (host.empty())
        problems.emplace_back("host vazio");
    if (port == 0)
        problems.emplace_back("porta inválida");
    if (colorDepth != 8 && colorDepth != 15 && colorDepth != 16 && colorDepth != 24 && colorDepth != 32)
        problems.emplace_back("profundidade de cor inválida");
    if ((desktopWidth == 0) != (desktopHeight == 0))
        problems.emplace_back("largura e altura devem ser definidas juntas");
    if (desktopWidth != 0 &&
        (desktopWidth < 200 || desktopWidth > 8192 || desktopHeight < 200 || desktopHeight > 8192))
        problems.emplace_back("resolução fora do intervalo 200–8192");
    if (static_cast<unsigned>(keyboardHook) > 2)
        problems.emplace_back("modo de teclado inválido");
    for (const auto& drive : redirectedDrives) {
        // Checagem lexical rápida; a checagem pelo caminho real (symlinks,
        // "/./" etc.) é feita em DriveRedirection antes de conectar.
        const bool onlySlashes =
            !drive.empty() && std::all_of(drive.begin(), drive.end(), [](char c) { return c == '/'; });
        if (onlySlashes)
            problems.emplace_back("compartilhar a raiz do sistema não é permitido");
    }
    return problems;
}

} // namespace zenor::core
