#include "transfer/PathSafety.h"

#include <array>
#include <cctype>

namespace zenor::transfer {

std::string sanitizeRemoteName(std::string_view name) {
    std::string out;
    out.reserve(name.size());
    for (const char c : name) {
        const auto uc = static_cast<unsigned char>(c);
        if (c == '/' || c == '\\' || uc < 0x20 || c == ':')
            out.push_back('_');
        else
            out.push_back(c);
    }
    // Remove espaços/pontos de borda (inválidos no Windows, enganosos no Linux).
    while (!out.empty() && (out.front() == ' ' || out.front() == '.'))
        out.erase(out.begin());
    while (!out.empty() && (out.back() == ' ' || out.back() == '.'))
        out.pop_back();

    if (out.empty() || out == "_")
        return "arquivo";

    // Nomes reservados do Windows (importa ao enviar para o lado remoto).
    static constexpr std::array reserved = {"CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4",
                                            "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3",
                                            "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    const auto dot = out.find('.');
    std::string stem = (dot == std::string::npos) ? out : out.substr(0, dot);
    for (auto& ch : stem)
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    for (const auto* r : reserved) {
        if (stem == r) {
            out.insert(out.begin(), '_');
            break;
        }
    }
    return out;
}

std::string safeLocalName(std::string_view name) {
    if (name.empty() || name == "." || name == "..")
        return {};
    std::string out(name.substr(0, 255)); // limite dos sistemas de arquivos
    for (auto& c : out)
        if (c == '/' || static_cast<unsigned char>(c) < 0x20 || c == 0x7f)
            c = '_';
    return out;
}

bool isLexicallyWithin(const std::filesystem::path& root, const std::filesystem::path& candidate) {
    const auto normRoot = root.lexically_normal();
    const auto normCand = candidate.lexically_normal();
    const auto rel = normCand.lexically_relative(normRoot);
    if (rel.empty())
        return false;
    auto it = rel.begin();
    return *it != ".." && rel.native() != ".";
}

std::string nextAvailableName(const std::string& fileName,
                              const std::function<bool(const std::string&)>& exists) {
    if (!exists(fileName))
        return fileName;
    std::string stem = fileName;
    std::string ext;
    // Última extensão; arquivos ocultos tipo ".bashrc" não são divididos.
    const auto dot = fileName.rfind('.');
    if (dot != std::string::npos && dot != 0) {
        stem = fileName.substr(0, dot);
        ext = fileName.substr(dot);
    }
    for (int i = 1; i < 10000; ++i) {
        const std::string candidate = stem + " (" + std::to_string(i) + ")" + ext;
        if (!exists(candidate))
            return candidate;
    }
    return stem + " (copia)" + ext;
}

} // namespace zenor::transfer
