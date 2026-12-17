#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace zenor::devices {

// Redirecionamento de unidades (seletor "Unidades" do MSTSC adaptado ao
// Linux). As entradas vêm do perfil (chave drivestoredirect) e podem ser:
//   caminho absoluto     uma pasta escolhida
//   "%"                  a pasta pessoal
//   "*"                  todas as unidades: volumes montados agora e os
//                        conectados depois
//   "DynamicDrives"      só as unidades conectadas depois
//   "C:\" etc.           letras do Windows (não existem aqui: ignoradas)
// Toda decisão é tomada pelo caminho real (symlinks resolvidos): a raiz do
// sistema é recusada sempre; pasta pessoal e "todas as unidades" exigem
// confirmação explícita.

struct MountedVolume {
    std::string path;  // ponto de montagem (/media/usuario/PENDRIVE)
    std::string label; // nome curto (PENDRIVE)
};

// Volumes que o usuário pode compartilhar, a partir de /proc/mounts: os
// pontos de montagem diretos de /media/<usuário>, /run/media/<usuário>,
// /media e /mnt (os mesmos lugares que o FreeRDP observa).
[[nodiscard]] std::vector<MountedVolume> parseMountedVolumes(std::string_view procMounts,
                                                             std::string_view user);
[[nodiscard]] std::vector<MountedVolume> currentMountedVolumes();

enum class DriveKind {
    Folder,
    Home,
    AllDrives,
    LaterDrives,
    Root,          // recusado sempre
    WindowsLetter, // ignorado
    Missing,       // pasta não existe
};

struct DriveEntryInfo {
    std::string entry; // como está no perfil
    DriveKind kind = DriveKind::Folder;
    std::filesystem::path resolvedPath; // caminho real (Folder/Home)
    bool sensitive = false;             // exige confirmação explícita
};

[[nodiscard]] DriveEntryInfo classifyDrive(const std::string& entry, const std::filesystem::path& home);

struct SharedDrive {
    std::string name; // nome visto no Windows ("Documentos em <computador>")
    std::string path;
};

// O que vai de fato para o FreeRDP.
struct DrivePlan {
    std::vector<SharedDrive> drives;
    bool hotplug = false;             // acompanhar unidades conectadas depois
    std::vector<std::string> refused; // recusadas (raiz, sensíveis sem confirmação)
    std::vector<std::string> ignored; // letras do Windows, pastas inexistentes
};

// 'confirmed' = o usuário confirmou os compartilhamentos sensíveis (pasta
// pessoal, todas as unidades). Sem confirmação, eles são recusados.
[[nodiscard]] DrivePlan planDrives(const std::vector<std::string>& entries, const std::filesystem::path& home,
                                   const std::vector<MountedVolume>& volumes, bool confirmed);

// Nome de dispositivo aceito pelo RDP: ASCII sem espaços nem símbolos
// proibidos; acentos comuns são transliterados ("Música" -> "Musica").
[[nodiscard]] std::string deviceNameFor(std::string_view label);

} // namespace zenor::devices
