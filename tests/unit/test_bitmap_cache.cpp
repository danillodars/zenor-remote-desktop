// Cache persistente de bitmaps: o arquivo precisa estar no formato v3 que o
// canal gráfico do FreeRDP lê, ou a conexão cai logo depois do logon.
#include "ztest.h"

#include "core/BitmapCacheFile.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <unistd.h>

using namespace zenor::core;
namespace fs = std::filesystem;

namespace {

fs::path freshDir() {
    const auto dir = fs::temp_directory_path() / ("zenor-test-bmc-" + std::to_string(::getpid()));
    fs::remove_all(dir);
    return dir;
}

std::vector<unsigned char> readAll(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void writeBytes(const fs::path& file, const std::vector<unsigned char>& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void put16(std::vector<unsigned char>& v, std::uint16_t x) {
    v.push_back(static_cast<unsigned char>(x & 0xFF));
    v.push_back(static_cast<unsigned char>(x >> 8));
}

std::vector<unsigned char> header() {
    return {'R', 'D', 'P', '8', 'b', 'm', 'p', '\0', 0x06, 0x00, 0x00, 0x00};
}

// Uma entrada v3: chave de 64 bits, largura, altura e os pixels.
void appendEntry(std::vector<unsigned char>& v, std::uint16_t w, std::uint16_t h, std::size_t pixelBytes) {
    for (int i = 0; i < 8; ++i)
        v.push_back(static_cast<unsigned char>(0x10 + i));
    put16(v, w);
    put16(v, h);
    v.insert(v.end(), pixelBytes, 0x7F);
}

fs::perms permsOf(const fs::path& p) {
    return fs::status(p).permissions() & fs::perms::mask;
}

} // namespace

ZTEST(arquivo_ausente_vira_cache_v3_vazio) {
    const auto dir = freshDir() / "bitmapcache";
    const auto file = dir / "servidor.bmc";
    ZCHECK(preparePersistentBitmapCache(file));
    ZCHECK(readAll(file) == header());
    ZCHECK(isValidBitmapCacheV3(file));
    // Pedaços da tela remota: só o dono lê.
    ZCHECK(permsOf(dir) == fs::perms::owner_all);
    ZCHECK(permsOf(file) == (fs::perms::owner_read | fs::perms::owner_write));
    ZCHECK(!fs::exists(dir / "servidor.bmc.tmp"));
}

ZTEST(cache_v3_integro_e_mantido) {
    const auto file = freshDir() / "bitmapcache" / "servidor.bmc";
    auto bytes = header();
    appendEntry(bytes, 64, 64, 64 * 64 * 4);
    appendEntry(bytes, 16, 8, 16 * 8 * 4);
    writeBytes(file, bytes);
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read |
                              fs::perms::others_read);
    ZCHECK(isValidBitmapCacheV3(file));
    ZCHECK(preparePersistentBitmapCache(file));
    ZCHECK(readAll(file) == bytes); // nada perdido
    ZCHECK(permsOf(file) == (fs::perms::owner_read | fs::perms::owner_write));
}

ZTEST(cache_invalido_e_trocado_por_vazio) {
    const auto dir = freshDir() / "bitmapcache";
    const auto file = dir / "servidor.bmc";

    // Arquivo vazio (gravação interrompida antes do cabeçalho).
    writeBytes(file, {});
    ZCHECK(!isValidBitmapCacheV3(file));
    ZCHECK(preparePersistentBitmapCache(file));
    ZCHECK(readAll(file) == header());

    // Versão 2 (o cache legado grava no mesmo arquivo): entrada de 20 bytes.
    std::vector<unsigned char> v2;
    for (int i = 0; i < 8; ++i)
        v2.push_back(0x01);
    put16(v2, 64);
    put16(v2, 64);
    v2.insert(v2.end(), {0x00, 0x40, 0x00, 0x00, 0x11, 0x00, 0x00, 0x00});
    v2.insert(v2.end(), 64 * 64 * 4, 0x55);
    writeBytes(file, v2);
    ZCHECK(!isValidBitmapCacheV3(file));
    ZCHECK(preparePersistentBitmapCache(file));
    ZCHECK(readAll(file) == header());

    // Última entrada cortada no meio dos pixels.
    auto cut = header();
    appendEntry(cut, 64, 64, 64 * 64 * 4);
    appendEntry(cut, 64, 64, 1000);
    writeBytes(file, cut);
    ZCHECK(!isValidBitmapCacheV3(file));
    ZCHECK(preparePersistentBitmapCache(file));
    ZCHECK(readAll(file) == header());

    // Cabeçalho de entrada incompleto.
    auto partial = header();
    partial.insert(partial.end(), {0x01, 0x02, 0x03});
    writeBytes(file, partial);
    ZCHECK(!isValidBitmapCacheV3(file));

    // Entrada de tamanho zero.
    auto zero = header();
    appendEntry(zero, 0, 64, 0);
    writeBytes(file, zero);
    ZCHECK(!isValidBitmapCacheV3(file));
}

ZTEST(pasta_aberta_e_fechada_para_outros_usuarios) {
    const auto dir = freshDir() / "bitmapcache";
    fs::create_directories(dir);
    fs::permissions(dir, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                             fs::perms::others_read | fs::perms::others_exec);
    ZCHECK(preparePersistentBitmapCache(dir / "servidor.bmc"));
    ZCHECK(permsOf(dir) == fs::perms::owner_all);
}

ZTEST(link_simbolico_no_lugar_do_cache_nao_e_seguido) {
    const auto base = freshDir();
    const auto dir = base / "bitmapcache";
    fs::create_directories(dir);
    const auto target = base / "outro-arquivo";
    writeBytes(target, {'n', 'a', 'o', ' ', 'm', 'e', 'x', 'a'});
    const auto file = dir / "servidor.bmc";
    fs::create_symlink(target, file);
    ZCHECK(!isValidBitmapCacheV3(file));
    ZCHECK(preparePersistentBitmapCache(file));
    ZCHECK(!fs::is_symlink(file));
    ZCHECK(readAll(file) == header());
    ZCHECK(readAll(target) == std::vector<unsigned char>({'n', 'a', 'o', ' ', 'm', 'e', 'x', 'a'}));
}

ZTEST(sem_pasta_utilizavel_segue_sem_cache) {
    const auto base = freshDir();
    writeBytes(base / "arquivo", {'x'});
    ZCHECK(!preparePersistentBitmapCache(base / "arquivo" / "servidor.bmc"));
    ZCHECK(!preparePersistentBitmapCache(fs::path()));
    fs::remove_all(base);
}

ZTEST_MAIN()
