// Teste de ponta a ponta da sessão RDP contra um servidor de teste feito
// com a biblioteca de servidor do FreeRDP (sem Windows). Cobre o caminho
// real de FreeRdpSession: TLS e certificado, teclado (inclusive Pause e
// Ctrl+Alt+Del), sincronização de Caps/Num Lock, roda do mouse, cursor
// remoto, quadros, a área de transferência (canal cliprdr real, nos dois
// sentidos e depois de reconectar; arquivos com as regras do Windows:
// capacidades de FileContents, lista CLIPRDR_FILELIST e leitura pelo FUSE)
// e a classificação do fim da sessão
// (motivo informado pelo servidor, rede perdida, certificado recusado,
// segurança antiga). Do PRD de robustez: a sessão só conta como
// estabelecida com o primeiro quadro (ROB-01), uma queda logo depois do
// logon termina em erro próprio (ROB-02, ROB-03, NFR-07) e a lista de
// chaves do cache persistente confere com a tabela de contornos (CMP-03).
//
// Uso: test_session_e2e <cert.pem> <key.pem>
#include "ztest.h"

#include "core/BitmapCacheFile.h"
#include "core/DiagnosticLog.h"
#include "core/FreeRdpCompat.h"
#include "core/RdpFile.h" // UTF-16LE <-> UTF-8
#include "input/PointerEncoding.h"
#include "rdp/FreeRdpLog.h"
#include "rdp/FreeRdpSession.h"

#include <freerdp/cache/persistent.h>
#include <freerdp/channels/channels.h>
#include <freerdp/channels/cliprdr.h>
#include <freerdp/channels/wtsvc.h>
#include <freerdp/crypto/certificate.h>
#include <freerdp/crypto/privatekey.h>
#include <freerdp/freerdp.h>
#include <freerdp/input.h>
#include <freerdp/listener.h>
#include <freerdp/peer.h>
#include <freerdp/pointer.h>
#include <freerdp/server/cliprdr.h>
#include <freerdp/settings.h>
#include <freerdp/update.h>
#include <freerdp/utils/cliprdr_utils.h>
#include <unistd.h>
#include <winpr/shell.h>
#include <winpr/string.h>
#include <winpr/synch.h>
#include <winpr/user.h>
#include <winpr/wtsapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using namespace zenor;

namespace {

std::string gCertFile;
std::string gKeyFile;

// O que o servidor deve fazer com a próxima conexão.
enum class Ending { Stay, ErrorInfo, DropSocket };

struct ServerState {
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<std::pair<UINT16, UINT8>> keys; // (flags, code)
    std::vector<UINT16> mouseFlags;
    std::vector<UINT16> extendedMouseFlags;
    std::vector<UINT32> syncFlags;
    std::vector<UINT16> unicode;
    bool activated = false;
    bool legacyOnly = false; // só segurança RDP antiga (sem TLS)
    // Área de transferência vista pelo servidor.
    bool clipboardCapabilities = false;              // o cliente respondeu ao Monitor Ready
    std::vector<std::vector<UINT32>> clipboardLists; // listas de formatos do cliente
    std::string clipboardText;                       // texto que o cliente entregou (UTF-8)
    UINT32 clipboardClientFlags = 0;                 // generalFlags das capacidades do cliente
    std::vector<UINT16> clipboardListFlags;          // msgFlags de cada lista do cliente
    std::vector<std::string> clientFileNames;        // arquivos que o cliente anunciou
    std::string clientFileData;                      // conteúdo lido do cliente (FileContents)
    // 1 = errinfo, 2 = derrubar socket, 3 = anunciar texto na área de
    // transferência, 4 = anunciar um arquivo
    std::atomic<int> command{0};
    // Como o Windows com a lista de chaves recusada (04/12/2026): aceita o
    // logon, não envia nenhum quadro e fecha a conexão logo depois.
    std::atomic<bool> dropAfterActivate{false};
    // Atrasa o primeiro quadro (ms): a sessão não pode contar como
    // estabelecida antes dele (ROB-01).
    std::atomic<int> firstFrameDelayMs{0};
    std::atomic<bool> stop{false};

    template <typename Pred>
    bool waitFor(Pred pred, std::chrono::milliseconds timeout = 8s) {
        std::unique_lock<std::mutex> lock(mutex);
        return cv.wait_for(lock, timeout, pred);
    }
};

ServerState gServer;

struct PeerContext {
    rdpContext base;
};

BOOL onKeyboard(rdpInput* /*input*/, UINT16 flags, UINT8 code) {
    {
        const std::lock_guard<std::mutex> lock(gServer.mutex);
        gServer.keys.emplace_back(flags, code);
    }
    gServer.cv.notify_all();
    return TRUE;
}

BOOL onUnicode(rdpInput* /*input*/, UINT16 /*flags*/, UINT16 code) {
    {
        const std::lock_guard<std::mutex> lock(gServer.mutex);
        gServer.unicode.push_back(code);
    }
    gServer.cv.notify_all();
    return TRUE;
}

BOOL onMouse(rdpInput* /*input*/, UINT16 flags, UINT16 /*x*/, UINT16 /*y*/) {
    {
        const std::lock_guard<std::mutex> lock(gServer.mutex);
        gServer.mouseFlags.push_back(flags);
    }
    gServer.cv.notify_all();
    return TRUE;
}

BOOL onExtendedMouse(rdpInput* /*input*/, UINT16 flags, UINT16 /*x*/, UINT16 /*y*/) {
    {
        const std::lock_guard<std::mutex> lock(gServer.mutex);
        gServer.extendedMouseFlags.push_back(flags);
    }
    gServer.cv.notify_all();
    return TRUE;
}

BOOL onSync(rdpInput* /*input*/, UINT32 flags) {
    {
        const std::lock_guard<std::mutex> lock(gServer.mutex);
        gServer.syncFlags.push_back(flags);
    }
    gServer.cv.notify_all();
    return TRUE;
}

BOOL onPostConnect(freerdp_peer* /*client*/) {
    return TRUE;
}

void sendPointerAndFrame(freerdp_peer* client) {
    rdpContext* ctx = client->context;
    rdpUpdate* update = ctx->update;

    // Cursor 32x32 de 32 bits (todo opaco, vermelho).
    std::vector<BYTE> xorMask(32 * 32 * 4, 0);
    for (std::size_t i = 0; i < xorMask.size(); i += 4) {
        xorMask[i + 2] = 0xFF;
        xorMask[i + 3] = 0xFF;
    }
    std::vector<BYTE> andMask(32 * 32 / 8, 0);
    POINTER_NEW_UPDATE ptr = {};
    ptr.xorBpp = 32;
    ptr.colorPtrAttr.cacheIndex = 0;
    ptr.colorPtrAttr.hotSpotX = 3;
    ptr.colorPtrAttr.hotSpotY = 4;
    ptr.colorPtrAttr.width = 32;
    ptr.colorPtrAttr.height = 32;
    ptr.colorPtrAttr.lengthXorMask = static_cast<UINT16>(xorMask.size());
    ptr.colorPtrAttr.lengthAndMask = static_cast<UINT16>(andMask.size());
    ptr.colorPtrAttr.xorMaskData = xorMask.data();
    ptr.colorPtrAttr.andMaskData = andMask.data();
    (void)update->pointer->PointerNew(ctx, &ptr);

    // Um retângulo de 64x64 (bitmap sem compressão).
    std::vector<BYTE> pixels(64 * 64 * 4, 0x80);
    BITMAP_DATA data = {};
    data.destLeft = 10;
    data.destTop = 20;
    data.destRight = 10 + 64 - 1;
    data.destBottom = 20 + 64 - 1;
    data.width = 64;
    data.height = 64;
    data.bitsPerPixel = 32;
    data.compressed = FALSE;
    data.bitmapLength = static_cast<UINT32>(pixels.size());
    data.bitmapDataStream = pixels.data();
    BITMAP_UPDATE bitmap = {};
    bitmap.number = 1;
    bitmap.rectangles = &data;
    (void)update->BitmapUpdate(ctx, &bitmap);
}

// Quando esta conexão (thread do peer) deve fechar ou enviar o quadro
// atrasado; zero = nada pendente.
thread_local std::chrono::steady_clock::time_point tDropAt{};
thread_local std::chrono::steady_clock::time_point tFrameAt{};

BOOL onActivate(freerdp_peer* client) {
    const auto now = std::chrono::steady_clock::now();
    if (gServer.dropAfterActivate.load())
        tDropAt = now + 300ms; // depois de o freerdp_connect do cliente voltar
    else if (const int delay = gServer.firstFrameDelayMs.load(); delay > 0)
        tFrameAt = now + std::chrono::milliseconds(delay);
    else
        sendPointerAndFrame(client);
    {
        const std::lock_guard<std::mutex> lock(gServer.mutex);
        gServer.activated = true;
    }
    gServer.cv.notify_all();
    return TRUE;
}

// --- Área de transferência do servidor (thread do canal cliprdr) -----------

// O que o "Windows" tem copiado: CRLF e caracteres fora do ASCII.
constexpr const char* kServerClipboardText = "Olá do servidor ✓\r\nlinha 2";

// O arquivo que o "Windows" tem copiado (remoto -> local).
constexpr UINT32 kServerFileGroupId = 0xC0B0;
constexpr UINT32 kServerFileContentsId = 0xC0B1;
constexpr const char* kServerFileName = "relatorio.txt";
constexpr const char* kServerFileData = "Conteúdo do arquivo no Windows ✓\r\nlinha 2\r\n";

// O formato que o servidor pediu ao cliente por último.
std::atomic<UINT32> gRequestedFormat{0};

UINT srvClientCapabilities(CliprdrServerContext* /*context*/, const CLIPRDR_CAPABILITIES* caps) {
    UINT32 flags = 0;
    const auto* set = reinterpret_cast<const BYTE*>(caps->capabilitySets);
    for (UINT32 i = 0; i < caps->cCapabilitiesSets && set != nullptr; ++i) {
        const auto* header = reinterpret_cast<const CLIPRDR_CAPABILITY_SET*>(set);
        if (header->capabilitySetType == CB_CAPSTYPE_GENERAL)
            flags = reinterpret_cast<const CLIPRDR_GENERAL_CAPABILITY_SET*>(set)->generalFlags;
        set += sizeof(CLIPRDR_GENERAL_CAPABILITY_SET);
    }
    {
        const std::lock_guard<std::mutex> lock(gServer.mutex);
        gServer.clipboardCapabilities = true;
        gServer.clipboardClientFlags = flags;
    }
    gServer.cv.notify_all();
    return CHANNEL_RC_OK;
}

UINT srvClientFormatList(CliprdrServerContext* context, const CLIPRDR_FORMAT_LIST* list) {
    std::vector<UINT32> ids;
    bool hasText = false;
    UINT32 fileGroup = 0;
    for (UINT32 i = 0; i < list->numFormats; ++i) {
        ids.push_back(list->formats[i].formatId);
        hasText = hasText || list->formats[i].formatId == CF_UNICODETEXT;
        if (list->formats[i].formatName != nullptr &&
            std::strcmp(list->formats[i].formatName, "FileGroupDescriptorW") == 0)
            fileGroup = list->formats[i].formatId;
    }
    UINT32 clientFlags = 0;
    {
        const std::lock_guard<std::mutex> lock(gServer.mutex);
        gServer.clipboardLists.push_back(std::move(ids));
        gServer.clipboardListFlags.push_back(list->common.msgFlags);
        clientFlags = gServer.clipboardClientFlags;
    }
    gServer.cv.notify_all();

    CLIPRDR_FORMAT_LIST_RESPONSE response = {};
    response.common.msgType = CB_FORMAT_LIST_RESPONSE;
    response.common.msgFlags = CB_RESPONSE_OK;
    const UINT rc = context->ServerFormatListResponse(context, &response);
    if (rc != CHANNEL_RC_OK)
        return rc;
    // Como o Windows: arquivos só com um cliente que anunciou a transferência
    // por FileContents (CB_STREAM_FILECLIP_ENABLED); sem isso, nem os pede.
    const bool streams = (clientFlags & CB_STREAM_FILECLIP_ENABLED) != 0 &&
                         (clientFlags & CB_FILECLIP_NO_FILE_PATHS) != 0;
    const UINT32 wanted = fileGroup != 0 && streams ? fileGroup : hasText ? CF_UNICODETEXT : 0;
    if (wanted == 0)
        return CHANNEL_RC_OK;
    // Como o Windows ao colar: pede o formato ao cliente.
    gRequestedFormat = wanted;
    CLIPRDR_FORMAT_DATA_REQUEST request = {};
    request.common.msgType = CB_FORMAT_DATA_REQUEST;
    request.requestedFormatId = wanted;
    return context->ServerFormatDataRequest(context, &request);
}

UINT srvClientFormatListResponse(CliprdrServerContext* /*context*/,
                                 const CLIPRDR_FORMAT_LIST_RESPONSE* /*response*/) {
    return CHANNEL_RC_OK;
}

// A lista de arquivos do cliente: guarda os nomes e lê o primeiro inteiro
// por FileContents, como o Explorer do Windows ao colar.
UINT readClientFiles(CliprdrServerContext* context, const CLIPRDR_FORMAT_DATA_RESPONSE* response) {
    FILEDESCRIPTORW* files = nullptr;
    UINT32 count = 0;
    if (cliprdr_parse_file_list(response->requestedFormatData, response->common.dataLen, &files, &count) !=
            CHANNEL_RC_OK ||
        count == 0) {
        free(files);
        return CHANNEL_RC_OK;
    }
    const UINT32 size = files[0].nFileSizeLow;
    {
        const std::lock_guard<std::mutex> lock(gServer.mutex);
        for (UINT32 i = 0; i < count; ++i) {
            char* name = ConvertWCharNToUtf8Alloc(files[i].cFileName, ARRAYSIZE(files[i].cFileName), nullptr);
            gServer.clientFileNames.emplace_back(name != nullptr ? name : "");
            free(name);
        }
    }
    free(files);
    gServer.cv.notify_all();
    CLIPRDR_FILE_CONTENTS_REQUEST request = {};
    request.common.msgType = CB_FILECONTENTS_REQUEST;
    request.streamId = 1;
    request.listIndex = 0;
    request.dwFlags = FILECONTENTS_RANGE;
    request.cbRequested = size;
    return context->ServerFileContentsRequest(context, &request);
}

UINT srvClientFileContentsResponse(CliprdrServerContext* /*context*/,
                                   const CLIPRDR_FILE_CONTENTS_RESPONSE* response) {
    if ((response->common.msgFlags & CB_RESPONSE_OK) == 0 || response->requestedData == nullptr)
        return CHANNEL_RC_OK;
    {
        const std::lock_guard<std::mutex> lock(gServer.mutex);
        gServer.clientFileData.assign(reinterpret_cast<const char*>(response->requestedData),
                                      response->cbRequested);
    }
    gServer.cv.notify_all();
    return CHANNEL_RC_OK;
}

// O cliente lê o arquivo do servidor (colou no Linux): tamanho ou trecho.
UINT srvClientFileContentsRequest(CliprdrServerContext* context,
                                  const CLIPRDR_FILE_CONTENTS_REQUEST* request) {
    const std::string data = kServerFileData;
    std::string payload;
    if (request->listIndex == 0 && (request->dwFlags & FILECONTENTS_SIZE) != 0) {
        const UINT64 size = data.size();
        payload.assign(reinterpret_cast<const char*>(&size), sizeof size);
    } else if (request->listIndex == 0 && (request->dwFlags & FILECONTENTS_RANGE) != 0) {
        const std::size_t pos = request->nPositionLow;
        if (pos < data.size())
            payload = data.substr(pos, request->cbRequested);
    }
    CLIPRDR_FILE_CONTENTS_RESPONSE response = {};
    response.common.msgType = CB_FILECONTENTS_RESPONSE;
    response.common.msgFlags = payload.empty() && (request->dwFlags & FILECONTENTS_SIZE) != 0
                                   ? CB_RESPONSE_FAIL
                                   : CB_RESPONSE_OK;
    response.streamId = request->streamId;
    response.cbRequested = static_cast<UINT32>(payload.size());
    response.requestedData = reinterpret_cast<const BYTE*>(payload.data());
    return context->ServerFileContentsResponse(context, &response);
}

UINT srvClientFormatDataResponse(CliprdrServerContext* context,
                                 const CLIPRDR_FORMAT_DATA_RESPONSE* response) {
    if ((response->common.msgFlags & CB_RESPONSE_OK) == 0 || response->requestedFormatData == nullptr)
        return CHANNEL_RC_OK;
    if (gRequestedFormat.load() != CF_UNICODETEXT)
        return readClientFiles(context, response);
    std::string_view bytes(reinterpret_cast<const char*>(response->requestedFormatData),
                           response->common.dataLen & ~1u);
    while (bytes.size() >= 2 && bytes[bytes.size() - 1] == '\0' && bytes[bytes.size() - 2] == '\0')
        bytes.remove_suffix(2);
    {
        const std::lock_guard<std::mutex> lock(gServer.mutex);
        gServer.clipboardText = core::text::utf16LeToUtf8(bytes);
    }
    gServer.cv.notify_all();
    return CHANNEL_RC_OK;
}

// O cliente colou no Linux: entrega o texto do servidor.
UINT srvClientFormatDataRequest(CliprdrServerContext* context, const CLIPRDR_FORMAT_DATA_REQUEST* request) {
    std::string payload;
    if (request->requestedFormatId == CF_UNICODETEXT) {
        payload = core::text::utf8ToUtf16Le(kServerClipboardText);
        payload.append(2, '\0');
    } else if (request->requestedFormatId == kServerFileGroupId) {
        FILEDESCRIPTORW file = {};
        file.dwFlags = FD_ATTRIBUTES | FD_FILESIZE;
        file.dwFileAttributes = FILE_ATTRIBUTE_NORMAL;
        file.nFileSizeLow = static_cast<DWORD>(std::strlen(kServerFileData));
        (void)ConvertUtf8ToWChar(kServerFileName, file.cFileName, ARRAYSIZE(file.cFileName));
        BYTE* list = nullptr;
        UINT32 size = 0;
        if (cliprdr_serialize_file_list(&file, 1, &list, &size) == CHANNEL_RC_OK && list != nullptr)
            payload.assign(reinterpret_cast<const char*>(list), size);
        free(list);
    }
    CLIPRDR_FORMAT_DATA_RESPONSE response = {};
    response.common.msgType = CB_FORMAT_DATA_RESPONSE;
    response.common.msgFlags = payload.empty() ? CB_RESPONSE_FAIL : CB_RESPONSE_OK;
    response.common.dataLen = static_cast<UINT32>(payload.size());
    response.requestedFormatData = payload.empty() ? nullptr : reinterpret_cast<const BYTE*>(payload.data());
    return context->ServerFormatDataResponse(context, &response);
}

CliprdrServerContext* startServerClipboard(HANDLE vcm, rdpContext* context) {
    CliprdrServerContext* cliprdr = cliprdr_server_context_new(vcm);
    if (cliprdr == nullptr)
        return nullptr;
    cliprdr->rdpcontext = context;
    cliprdr->useLongFormatNames = TRUE;
    // Capacidades do Windows 10/11 para arquivos (sem trava de dados).
    cliprdr->streamFileClipEnabled = TRUE;
    cliprdr->fileClipNoFilePaths = TRUE;
    cliprdr->autoInitializationSequence = TRUE; // capacidades + Monitor Ready
    cliprdr->ClientCapabilities = srvClientCapabilities;
    cliprdr->ClientFormatList = srvClientFormatList;
    cliprdr->ClientFormatListResponse = srvClientFormatListResponse;
    cliprdr->ClientFormatDataRequest = srvClientFormatDataRequest;
    cliprdr->ClientFormatDataResponse = srvClientFormatDataResponse;
    cliprdr->ClientFileContentsRequest = srvClientFileContentsRequest;
    cliprdr->ClientFileContentsResponse = srvClientFileContentsResponse;
    if (cliprdr->Start(cliprdr) != CHANNEL_RC_OK) {
        cliprdr_server_context_free(cliprdr);
        return nullptr;
    }
    return cliprdr;
}

void announceServerClipboard(CliprdrServerContext* cliprdr) {
    char htmlName[] = "HTML Format";
    CLIPRDR_FORMAT formats[2] = {};
    formats[0].formatId = CF_UNICODETEXT;
    formats[1].formatId = 0xC0A0;
    formats[1].formatName = htmlName;
    CLIPRDR_FORMAT_LIST list = {};
    list.common.msgType = CB_FORMAT_LIST;
    list.numFormats = 2;
    list.formats = formats;
    (void)cliprdr->ServerFormatList(cliprdr, &list);
}

// Como o Explorer ao copiar um arquivo: grupo de arquivos e FileContents.
void announceServerFiles(CliprdrServerContext* cliprdr) {
    char groupName[] = "FileGroupDescriptorW";
    char contentsName[] = "FileContents";
    CLIPRDR_FORMAT formats[2] = {};
    formats[0].formatId = kServerFileGroupId;
    formats[0].formatName = groupName;
    formats[1].formatId = kServerFileContentsId;
    formats[1].formatName = contentsName;
    CLIPRDR_FORMAT_LIST list = {};
    list.common.msgType = CB_FORMAT_LIST;
    list.numFormats = 2;
    list.formats = formats;
    (void)cliprdr->ServerFormatList(cliprdr, &list);
}

void peerMain(freerdp_peer* client) {
    client->ContextSize = sizeof(PeerContext);
    if (!freerdp_peer_context_new(client)) {
        freerdp_peer_free(client);
        return;
    }
    rdpSettings* s = client->context->settings;
    rdpCertificate* cert = freerdp_certificate_new_from_file(gCertFile.c_str());
    rdpPrivateKey* key = freerdp_key_new_from_file(gKeyFile.c_str());
    freerdp_settings_set_pointer_len(s, FreeRDP_RdpServerCertificate, cert, 1);
    freerdp_settings_set_pointer_len(s, FreeRDP_RdpServerRsaKey, key, 1);
    const bool legacy = gServer.legacyOnly;
    freerdp_settings_set_bool(s, FreeRDP_RdpSecurity, legacy ? TRUE : FALSE);
    freerdp_settings_set_bool(s, FreeRDP_TlsSecurity, legacy ? FALSE : TRUE);
    freerdp_settings_set_bool(s, FreeRDP_NlaSecurity, FALSE);
    freerdp_settings_set_bool(s, FreeRDP_ExtSecurity, FALSE);
    freerdp_settings_set_uint32(s, FreeRDP_EncryptionLevel, ENCRYPTION_LEVEL_CLIENT_COMPATIBLE);
    freerdp_settings_set_uint32(s, FreeRDP_ColorDepth, 32);
    freerdp_settings_set_bool(s, FreeRDP_SuppressOutput, TRUE);
    freerdp_settings_set_bool(s, FreeRDP_RefreshRect, TRUE);
    freerdp_settings_set_bool(s, FreeRDP_HasExtendedMouseEvent, TRUE);
    freerdp_settings_set_bool(s, FreeRDP_HasHorizontalWheel, TRUE);
    freerdp_settings_set_bool(s, FreeRDP_UnicodeInput, TRUE);

    client->PostConnect = onPostConnect;
    client->Activate = onActivate;
    rdpInput* input = client->context->input;
    input->KeyboardEvent = onKeyboard;
    input->UnicodeKeyboardEvent = onUnicode;
    input->MouseEvent = onMouse;
    input->ExtendedMouseEvent = onExtendedMouse;
    input->SynchronizeEvent = onSync;

    // Canais virtuais (como o servidor de exemplo do FreeRDP).
    HANDLE vcm = WTSOpenServerA(reinterpret_cast<LPSTR>(client->context));
    CliprdrServerContext* cliprdr = nullptr;

    if (vcm != nullptr && vcm != INVALID_HANDLE_VALUE && client->Initialize(client)) {
        while (!gServer.stop.load()) {
            HANDLE handles[MAXIMUM_WAIT_OBJECTS] = {};
            DWORD count = client->GetEventHandles(client, handles, MAXIMUM_WAIT_OBJECTS - 1);
            if (count == 0)
                break;
            handles[count++] = WTSVirtualChannelManagerGetEventHandle(vcm);
            WaitForMultipleObjects(count, handles, FALSE, 100);
            if (client->CheckFileDescriptor(client) != TRUE)
                break;
            if (WTSVirtualChannelManagerCheckFileDescriptor(vcm) != TRUE)
                break;
            // A área de transferência começa depois da ativação, se o
            // cliente pediu o canal (como o Windows com o rdpclip).
            if (cliprdr == nullptr && client->activated &&
                WTSVirtualChannelManagerIsChannelJoined(vcm, CLIPRDR_SVC_CHANNEL_NAME))
                cliprdr = startServerClipboard(vcm, client->context);
            const int cmd = gServer.command.exchange(0);
            if (cmd == 1) {
                freerdp_set_error_info(client->context->rdp, ERRINFO_DISCONNECTED_BY_OTHER_CONNECTION);
                (void)freerdp_send_error_info(client->context->rdp);
                std::this_thread::sleep_for(200ms);
                break;
            }
            if (cmd == 2)
                break; // fecha o socket sem aviso: "rede perdida" para o cliente
            if (cmd == 3 && cliprdr != nullptr)
                announceServerClipboard(cliprdr);
            if (cmd == 4 && cliprdr != nullptr)
                announceServerFiles(cliprdr);
            const auto now = std::chrono::steady_clock::now();
            if (tDropAt != std::chrono::steady_clock::time_point{} && now >= tDropAt)
                break; // sem quadro e sem motivo, como o Windows fez
            if (tFrameAt != std::chrono::steady_clock::time_point{} && now >= tFrameAt) {
                tFrameAt = {};
                sendPointerAndFrame(client);
            }
        }
        tDropAt = {};
        tFrameAt = {};
    }
    if (cliprdr != nullptr) {
        (void)cliprdr->Stop(cliprdr);
        cliprdr_server_context_free(cliprdr);
    }
    client->Disconnect(client);
    if (vcm != nullptr && vcm != INVALID_HANDLE_VALUE)
        WTSCloseServer(vcm);
    freerdp_peer_context_free(client);
    freerdp_peer_free(client);
}

std::mutex gPeersMutex;
std::vector<std::thread> gPeers;

BOOL onPeerAccepted(freerdp_listener* /*listener*/, freerdp_peer* client) {
    const std::lock_guard<std::mutex> lock(gPeersMutex);
    gPeers.emplace_back(peerMain, client);
    return TRUE;
}

class TestServer {
  public:
    bool start() {
        listener_ = freerdp_listener_new();
        if (listener_ == nullptr)
            return false;
        listener_->PeerAccepted = onPeerAccepted;
        for (port_ = 34389; port_ < 34489; ++port_)
            if (listener_->Open(listener_, "127.0.0.1", port_))
                break;
        if (port_ >= 34489)
            return false;
        thread_ = std::thread([this] {
            while (!gServer.stop.load()) {
                HANDLE handles[32] = {};
                const DWORD count = listener_->GetEventHandles(listener_, handles, 32);
                if (count == 0)
                    break;
                WaitForMultipleObjects(count, handles, FALSE, 100);
                if (!listener_->CheckFileDescriptor(listener_))
                    break;
            }
        });
        return true;
    }
    void stop() {
        gServer.stop = true;
        if (thread_.joinable())
            thread_.join();
        {
            const std::lock_guard<std::mutex> lock(gPeersMutex);
            for (auto& t : gPeers)
                if (t.joinable())
                    t.join();
            gPeers.clear();
        }
        if (listener_ != nullptr) {
            listener_->Close(listener_);
            freerdp_listener_free(listener_);
        }
        listener_ = nullptr;
    }
    [[nodiscard]] std::uint16_t port() const { return port_; }

  private:
    freerdp_listener* listener_ = nullptr;
    std::thread thread_;
    std::uint16_t port_ = 0;
};

TestServer gTestServer;

// Lado do cliente: guarda o que os callbacks recebem.
struct ClientObserver {
    std::mutex mutex;
    std::condition_variable cv;
    core::SessionState state = core::SessionState::Idle;
    core::FailureCategory category = core::FailureCategory::None;
    std::vector<core::SessionState> states; // todos, em ordem
    int certificatePrompts = 0;
    security::CertificateInfo certificate;
    security::CertificateDecision decision = security::CertificateDecision::AcceptOnce;
    int frames = 0;
    bool gotPointerShape = false;
    rdp::PointerShape pointer;
    rdp::ChannelStatus channels;
    int remoteFormatLists = 0;
    clipboard::RemoteClipboardFormats remoteFormats;

    rdp::SessionCallbacks callbacks() {
        rdp::SessionCallbacks cb;
        cb.onStateChanged = [this](core::SessionState s, core::FailureCategory c, const std::string&) {
            {
                const std::lock_guard<std::mutex> lock(mutex);
                state = s;
                category = c;
                states.push_back(s);
            }
            cv.notify_all();
        };
        cb.onVerifyCertificate = [this](const security::CertificateInfo& info, security::CertificateVerdict) {
            const std::lock_guard<std::mutex> lock(mutex);
            ++certificatePrompts;
            certificate = info;
            return decision;
        };
        // Servidor só-TLS: o FreeRDP pede credenciais antes do handshake.
        cb.onAuthenticate = [](rdp::AuthRequest& request) {
            request.username = "teste";
            request.password = "segredo";
            return true;
        };
        cb.onFrame = [this](const rdp::FrameView& frame) {
            {
                const std::lock_guard<std::mutex> lock(mutex);
                if (!frame.dirty.empty())
                    ++frames;
            }
            cv.notify_all();
        };
        cb.onPointer = [this](rdp::PointerKind kind, const rdp::PointerShape* shape) {
            {
                const std::lock_guard<std::mutex> lock(mutex);
                if (kind == rdp::PointerKind::Shape && shape != nullptr) {
                    gotPointerShape = true;
                    pointer = *shape;
                }
            }
            cv.notify_all();
        };
        cb.onChannelStatus = [this](const rdp::ChannelStatus& status) {
            {
                const std::lock_guard<std::mutex> lock(mutex);
                channels = status;
            }
            cv.notify_all();
        };
        cb.onRemoteClipboardFormats = [this](const clipboard::RemoteClipboardFormats& formats) {
            {
                const std::lock_guard<std::mutex> lock(mutex);
                remoteFormats = formats;
                ++remoteFormatLists;
            }
            cv.notify_all();
        };
        return cb;
    }

    template <typename Pred>
    bool waitFor(Pred pred, std::chrono::milliseconds timeout = 10s) {
        std::unique_lock<std::mutex> lock(mutex);
        return cv.wait_for(lock, timeout, pred);
    }
};

core::ConnectionProfile testProfile() {
    core::ConnectionProfile p;
    p.host = "127.0.0.1";
    p.port = gTestServer.port();
    p.enableNla = false; // o servidor de teste não tem NLA
    p.desktopWidth = 1024;
    p.desktopHeight = 768;
    p.redirectClipboard = false;
    p.audioMode = core::AudioMode::DoNotPlay;
    p.fileDropEnabled = false;
    p.redirectWebAuthn = false;
    p.autoReconnect = false;
    return p;
}

std::string expectedFingerprint() {
    rdpCertificate* cert = freerdp_certificate_new_from_file(gCertFile.c_str());
    char* fp = freerdp_certificate_get_fingerprint_by_hash(cert, "sha256");
    const std::string out = security::CertificatePolicy::normalizeFingerprint(fp != nullptr ? fp : "");
    free(fp);
    freerdp_certificate_free(cert);
    return out;
}

void resetServer() {
    const std::lock_guard<std::mutex> lock(gServer.mutex);
    gServer.keys.clear();
    gServer.mouseFlags.clear();
    gServer.extendedMouseFlags.clear();
    gServer.syncFlags.clear();
    gServer.unicode.clear();
    gServer.activated = false;
    gServer.clipboardCapabilities = false;
    gServer.clipboardLists.clear();
    gServer.clipboardText.clear();
    gServer.clipboardClientFlags = 0;
    gServer.clipboardListFlags.clear();
    gServer.clientFileNames.clear();
    gServer.clientFileData.clear();
    gServer.command = 0;
    gServer.dropAfterActivate = false;
    gServer.firstFrameDelayMs = 0;
}

bool sawState(ClientObserver& obs, core::SessionState s) {
    const std::lock_guard<std::mutex> lock(obs.mutex);
    return std::find(obs.states.begin(), obs.states.end(), s) != obs.states.end();
}

} // namespace

ZTEST(sessao_completa_contra_servidor_de_teste) {
    resetServer();
    ClientObserver obs; // declarado antes: sobrevive à thread da sessão
    rdp::FreeRdpSession session;
    ZCHECK(session.start(testProfile(), obs.callbacks()));
    ZCHECK(obs.waitFor([&] { return obs.state == core::SessionState::Connected; }));
    ZCHECK(gServer.waitFor([] { return gServer.activated; }));

    // Certificado autoassinado: perguntou uma vez, com o SHA-256 correto.
    {
        const std::lock_guard<std::mutex> lock(obs.mutex);
        ZCHECK_EQ(obs.certificatePrompts, 1);
        ZCHECK_EQ(obs.certificate.fingerprintSha256.size(), 64u);
        ZCHECK_EQ(obs.certificate.fingerprintSha256, expectedFingerprint());
        ZCHECK(obs.certificate.untrustedIssuer);
        ZCHECK(!obs.certificate.validTo.empty());
    }

    // Cursor remoto e quadro chegam ao cliente.
    ZCHECK(obs.waitFor([&] { return obs.gotPointerShape && obs.frames > 0; }));
    {
        const std::lock_guard<std::mutex> lock(obs.mutex);
        ZCHECK_EQ(obs.pointer.width, 32u);
        ZCHECK_EQ(obs.pointer.height, 32u);
        ZCHECK_EQ(obs.pointer.hotspotX, 3u);
        ZCHECK_EQ(obs.pointer.bgra.size(), 32u * 32u * 4u);
    }

    // Teclado: A, Ctrl+Alt+Del (como o tradutor envia), Pause.
    session.sendKey(0x1E, false, true);
    session.sendKey(0x1E, false, false);
    session.sendKey(0x1D, false, true);
    session.sendKey(0x38, false, true);
    session.sendKey(0x53, true, true);
    session.sendKey(0x53, true, false);
    session.sendKey(0x38, false, false);
    session.sendKey(0x1D, false, false);
    session.sendPause();
    // Foco com Caps Lock ligado.
    session.sendFocusIn(rdp::LockCaps | rdp::LockNum);
    // Roda: para baixo e para a direita.
    session.sendMouseWheel(-120, false, 100, 100);
    session.sendMouseWheel(120, true, 100, 100);
    session.sendMouseButton(rdp::MouseButton::X1, true, 100, 100);
    session.sendMouseButton(rdp::MouseButton::X1, false, 100, 100);
    session.sendUnicode(0x00E7, true); // ç

    ZCHECK(gServer.waitFor([] {
        return !gServer.syncFlags.empty() && gServer.mouseFlags.size() >= 2 &&
               gServer.extendedMouseFlags.size() >= 2 && !gServer.unicode.empty();
    }));
    {
        const std::lock_guard<std::mutex> lock(gServer.mutex);
        const auto has = [&](UINT16 flags, UINT8 code) {
            for (const auto& k : gServer.keys)
                if (k.first == flags && k.second == code)
                    return true;
            return false;
        };
        ZCHECK(has(0, 0x1E));
        ZCHECK(has(KBD_FLAGS_RELEASE, 0x1E));
        ZCHECK(has(KBD_FLAGS_EXTENDED, 0x53)); // Delete estendido = Ctrl+Alt+Del
        // Pause: sequência E1 1D 45 (o 0x45 sozinho seria o Num Lock).
        bool sawPause = false;
        bool loneNumLock = false;
        for (std::size_t i = 0; i < gServer.keys.size(); ++i) {
            const auto& k = gServer.keys[i];
            if (k.second != 0x45 || (k.first & KBD_FLAGS_RELEASE) != 0)
                continue;
            const bool afterE1 = i > 0 && (gServer.keys[i - 1].first & KBD_FLAGS_EXTENDED1) != 0 &&
                                 gServer.keys[i - 1].second == 0x1D;
            sawPause = sawPause || afterE1;
            loneNumLock = loneNumLock || !afterE1;
        }
        ZCHECK(sawPause);
        ZCHECK(!loneNumLock);
        // Sincronização dos locks.
        ZCHECK_EQ(gServer.syncFlags.back(), static_cast<UINT32>(rdp::LockCaps | rdp::LockNum));
        // Roda: o servidor lê -120 e +120 (o defeito antigo enviava -136).
        bool sawDown = false;
        bool sawRight = false;
        for (const auto f : gServer.mouseFlags) {
            if ((f & PTR_FLAGS_WHEEL) != 0 && input::decodeWheelRotation(f) == -120)
                sawDown = true;
            if ((f & PTR_FLAGS_HWHEEL) != 0 && input::decodeWheelRotation(f) == 120)
                sawRight = true;
        }
        ZCHECK(sawDown);
        ZCHECK(sawRight);
        ZCHECK((gServer.extendedMouseFlags.front() & PTR_XFLAGS_BUTTON1) != 0);
        ZCHECK_EQ(gServer.unicode.front(), 0x00E7);
    }

    // O servidor encerra informando o motivo (outra conexão assumiu).
    gServer.command = 1;
    ZCHECK(obs.waitFor([&] { return obs.state == core::SessionState::Disconnected; }));
    {
        const std::lock_guard<std::mutex> lock(obs.mutex);
        ZCHECK(obs.category == core::FailureCategory::ReplacedByOtherConnection);
    }
    session.stop();
}

ZTEST(queda_de_rede_e_classificada_como_rede_perdida) {
    resetServer();
    ClientObserver obs; // declarado antes: sobrevive à thread da sessão
    rdp::FreeRdpSession session;
    ZCHECK(session.start(testProfile(), obs.callbacks()));
    ZCHECK(obs.waitFor([&] { return obs.state == core::SessionState::Connected; }));
    ZCHECK(gServer.waitFor([] { return gServer.activated; }));
    gServer.command = 2;
    ZCHECK(obs.waitFor([&] { return obs.state == core::SessionState::Disconnected; }));
    {
        const std::lock_guard<std::mutex> lock(obs.mutex);
        ZCHECK(obs.category == core::FailureCategory::NetworkLost);
        ZCHECK(core::isTransient(obs.category)); // dispara a reconexão automática
    }
    session.stop();

    // Reconectar com o mesmo objeto de sessão (como a reconexão faz).
    resetServer();
    ZCHECK(session.start(testProfile(), obs.callbacks()));
    ZCHECK(obs.waitFor([&] { return obs.state == core::SessionState::Connected; }));
    session.stop();
}

// ROB-01: o retorno de freerdp_connect não basta; estabelecida só com o
// primeiro quadro.
ZTEST(estabelecida_so_com_o_primeiro_quadro) {
    resetServer();
    gServer.firstFrameDelayMs = 1500;
    ClientObserver obs; // declarado antes: sobrevive à thread da sessão
    rdp::FreeRdpSession session;
    ZCHECK(session.start(testProfile(), obs.callbacks()));
    ZCHECK(gServer.waitFor([] { return gServer.activated; }));
    std::this_thread::sleep_for(600ms);
    {
        const std::lock_guard<std::mutex> lock(obs.mutex);
        ZCHECK(obs.state != core::SessionState::Connected);
        ZCHECK_EQ(obs.frames, 0);
    }
    ZCHECK(obs.waitFor([&] { return obs.state == core::SessionState::Connected; }));
    {
        const std::lock_guard<std::mutex> lock(obs.mutex);
        ZCHECK(obs.frames > 0);
    }
    session.stop();
}

// ROB-02, ROB-03, NFR-07: o servidor aceita o logon e fecha a conexão
// antes de qualquer quadro. Erro próprio, em até 10 s, sem nunca ter
// contado como estabelecida (então sem reconexão automática).
ZTEST(queda_logo_depois_do_logon_termina_em_erro) {
    resetServer();
    gServer.dropAfterActivate = true;
    ClientObserver obs; // declarado antes: sobrevive à thread da sessão
    rdp::FreeRdpSession session;
    auto profile = testProfile();
    profile.autoReconnect = true;
    const auto started = std::chrono::steady_clock::now();
    ZCHECK(session.start(profile, obs.callbacks()));
    ZCHECK(gServer.waitFor([] { return gServer.activated; }));
    ZCHECK(obs.waitFor([&] { return obs.state == core::SessionState::Disconnected; }));
    const auto elapsed = std::chrono::steady_clock::now() - started;
    ZCHECK(elapsed < 10s);
    {
        const std::lock_guard<std::mutex> lock(obs.mutex);
        ZCHECK(obs.category == core::FailureCategory::DroppedAfterLogon);
        ZCHECK(!core::isTransient(obs.category)); // a primeira conexão não reconecta
        ZCHECK_EQ(obs.frames, 0);
    }
    ZCHECK(!sawState(obs, core::SessionState::Connected));
    session.stop();
}

// CMP-03: duas conexões seguidas com o cache persistente cheio, sem os
// contornos. A biblioteca de servidor do FreeRDP não expõe a lista de
// chaves recebida; o que ela leva vem das linhas de depuração do próprio
// cliente ("persistentKeyList count" e "totalEntriesCache"), pelo log de
// diagnóstico. Lista consistente: soma dos totais igual ao número de
// chaves. A tabela de contornos (core/FreeRdpCompat) tem de concordar: se
// o FreeRDP corrigir o defeito, este teste pede o limite superior.
ZTEST(lista_de_chaves_do_cache_persistente_confere_com_a_tabela) {
    const std::string home = std::getenv("HOME");
    const std::string file = home + "/bitmapcache/lista.bmc";
    auto& log = core::DiagnosticLog::instance();
    core::DiagnosticLog::Config config;
    config.directory = home + "/logs-cmp03";
    ZCHECK(log.enable(config));
    rdp::setFreeRdpDiagnosticLogging(true);

    auto profile = testProfile();
    profile.bitmapCache = true;
    rdp::SessionEnvironment env;
    env.bitmapCacheFile = file;
    env.applyCompatWorkarounds = false;

    // O cache cheio que uma sessão anterior teria gravado: mais chaves do
    // que cabem num PDU (169). Com o cache vazio o 3.33.1 nem envia a
    // lista, e o próprio servidor do FreeRDP não conclui a ativação (ver
    // docs/upstream/freerdp-persistent-key-list.md).
    constexpr int kKeys = 400;
    ZCHECK(core::preparePersistentBitmapCache(file));
    {
        rdpPersistentCache* pc = persistent_cache_new();
        bool ok = persistent_cache_open(pc, file.c_str(), TRUE, 3) >= 1;
        std::vector<BYTE> pixels(64 * 64 * 4, 0x55);
        for (int i = 0; ok && i < kKeys; ++i) {
            PERSISTENT_CACHE_ENTRY e = {};
            e.key64 = 0xA1B2C3D400000000ULL + static_cast<UINT64>(i);
            e.width = 64;
            e.height = 64;
            e.size = static_cast<UINT32>(pixels.size());
            e.data = pixels.data();
            ok = persistent_cache_write_entry(pc, &e) >= 1;
        }
        persistent_cache_free(pc);
        ZCHECK(ok);
    }

    for (int round = 0; round < 2; ++round) {
        resetServer();
        ClientObserver obs; // declarado antes: sobrevive à thread da sessão
        rdp::FreeRdpSession session;
        session.setEnvironment(env);
        ZCHECK(session.start(profile, obs.callbacks()));
        ZCHECK(session.appliedSettings().persistentBitmapCache);
        ZCHECK(session.appliedSettings().workarounds.empty());
        ZCHECK(obs.waitFor([&] { return obs.state == core::SessionState::Connected; }));
        session.stop();
    }
    rdp::setFreeRdpDiagnosticLogging(false);

    std::stringstream text;
    text << std::ifstream(log.currentFile()).rdbuf();
    log.disable();
    const std::string all = text.str();
    const std::regex countRe(R"(persistentKeyList count: (\d+))");
    const std::regex totalRe(
        R"(totalEntriesCache: \[0\]: (\d+) \[1\]: (\d+) \[2\]: (\d+) \[3\]: (\d+) \[4\]: (\d+))");
    std::vector<long> counts;
    std::vector<long> totals;
    const std::sregex_iterator end;
    for (auto it = std::sregex_iterator(all.begin(), all.end(), countRe); it != end; ++it)
        counts.push_back(std::stol((*it)[1]));
    for (auto it = std::sregex_iterator(all.begin(), all.end(), totalRe); it != end; ++it) {
        long sum = 0;
        for (int g = 1; g <= 5; ++g)
            sum += std::stol((*it)[g]);
        totals.push_back(sum);
    }
    ZCHECK_EQ(counts.size(), 2u); // uma lista por conexão
    ZCHECK_EQ(totals.size(), counts.size());
    if (counts.size() != 2 || totals.size() != 2)
        return;
    const auto version = rdp::FreeRdpSession::libraryVersion();
    const bool tableSaysBroken =
        core::featureDisabledByWorkaround(core::CompatFeature::PersistentBitmapCache, version);
    for (std::size_t i = 0; i < counts.size(); ++i) {
        ZCHECK(counts[i] > 0); // o cliente leu as chaves do arquivo
        const bool consistent = counts[i] == totals[i];
        if (consistent == tableSaysBroken)
            std::fprintf(stderr,
                         "FreeRDP %s: lista de chaves %s (chaves %ld, soma dos totais %ld), mas a tabela "
                         "de contornos diz o contrário. Atualize src/core/FreeRdpCompat.cpp.\n",
                         version.toString().c_str(), consistent ? "consistente" : "inconsistente", counts[i],
                         totals[i]);
        ZCHECK(consistent != tableSaysBroken);
    }
}

// Canal cliprdr real: Monitor Ready, listas de formatos e dados nos dois
// sentidos. Os callbacks do canal rodam na thread do cliprdr do FreeRDP,
// e a segunda volta repete tudo no mesmo objeto depois de stop/start
// (o caminho da reconexão automática).
ZTEST(area_de_transferencia_nos_dois_sentidos) {
    ClientObserver obs; // declarado antes: sobrevive à thread da sessão
    rdp::FreeRdpSession session;
    auto profile = testProfile();
    profile.redirectClipboard = true;

    for (int round = 0; round < 2; ++round) {
        resetServer();
        int listsBefore = 0;
        {
            const std::lock_guard<std::mutex> lock(obs.mutex);
            obs.channels = {};
            listsBefore = obs.remoteFormatLists;
        }
        ZCHECK(session.start(profile, obs.callbacks()));
        ZCHECK(obs.waitFor([&] { return obs.state == core::SessionState::Connected; }));

        // Monitor Ready: o cliente responde com capacidades e a lista local.
        ZCHECK(
            gServer.waitFor([] { return gServer.clipboardCapabilities && !gServer.clipboardLists.empty(); }));
        ZCHECK(obs.waitFor([&] { return obs.channels.clipboard; }));
        {
            // Sem estas capacidades o Windows desliga a cópia de arquivos
            // (04/12/2026: só o texto passava).
            const std::lock_guard<std::mutex> lock(gServer.mutex);
            ZCHECK((gServer.clipboardClientFlags & CB_USE_LONG_FORMAT_NAMES) != 0);
            ZCHECK((gServer.clipboardClientFlags & CB_STREAM_FILECLIP_ENABLED) != 0);
            ZCHECK((gServer.clipboardClientFlags & CB_FILECLIP_NO_FILE_PATHS) != 0);
            // [MS-RDPECLIP] 2.2.3.1: a lista de formatos vai com msgFlags 0.
            for (const UINT16 flags : gServer.clipboardListFlags)
                ZCHECK_EQ(flags, static_cast<UINT16>(0));
        }

        // Remoto -> local: a lista chega; o texto só é pedido ao colar.
        gServer.command = 3;
        ZCHECK(obs.waitFor([&] { return obs.remoteFormatLists > listsBefore; }));
        std::uint64_t serial = 0;
        {
            const std::lock_guard<std::mutex> lock(obs.mutex);
            ZCHECK(obs.remoteFormats.text);
            ZCHECK(obs.remoteFormats.html);
            ZCHECK(!obs.remoteFormats.image);
            serial = obs.remoteFormats.serial;
        }
        const auto fetched = session.fetchRemoteClipboard(clipboard::ClipboardKind::Text, serial, 5s);
        ZCHECK(fetched.has_value());
        if (fetched)
            ZCHECK_EQ(fetched->textUtf8, std::string("Olá do servidor ✓\nlinha 2"));
        // Uma lista antiga não serve mais.
        ZCHECK(!session.fetchRemoteClipboard(clipboard::ClipboardKind::Text, serial + 1, 2s).has_value());

        // Local -> remoto: o servidor recebe o texto com CRLF.
        clipboard::ClipboardContent local;
        local.textUtf8 = "Zenor → Windows ç\nfim";
        session.setLocalClipboard(local);
        ZCHECK(gServer.waitFor([] { return !gServer.clipboardText.empty(); }));
        {
            const std::lock_guard<std::mutex> lock(gServer.mutex);
            ZCHECK_EQ(gServer.clipboardText, std::string("Zenor → Windows ç\r\nfim"));
        }
        session.stop();
    }
}

// O que foi copiado antes de conectar, ou entre a queda e a reconexão, vale
// na sessão (até a 0.4.1, start() esvaziava a fila e o perdia). O conteúdo
// tem de ir já na primeira lista, a resposta ao Monitor Ready.
ZTEST(copiado_antes_de_conectar_chega_ao_servidor) {
    ClientObserver obs;
    rdp::FreeRdpSession session;
    auto profile = testProfile();
    profile.redirectClipboard = true;

    for (const std::string text : {"copiado antes", "copiado entre as conexões"}) {
        resetServer();
        clipboard::ClipboardContent local;
        local.textUtf8 = "substituído logo depois";
        session.setLocalClipboard(local);
        local.textUtf8 = text;
        session.setLocalClipboard(local);
        ZCHECK(session.start(profile, obs.callbacks()));
        ZCHECK(obs.waitFor([&] { return obs.state == core::SessionState::Connected; }));
        ZCHECK(gServer.waitFor([] { return !gServer.clipboardText.empty(); }));
        {
            const std::lock_guard<std::mutex> lock(gServer.mutex);
            ZCHECK_EQ(gServer.clipboardText, text);
            ZCHECK_EQ(gServer.clipboardLists.size(), std::size_t{1});
        }
        session.stop();
        const std::lock_guard<std::mutex> lock(obs.mutex);
        obs.state = core::SessionState::Idle;
    }
}

// Arquivos pela área de transferência, como com o Windows: copiar um
// arquivo no Linux e colar no Windows (o servidor pede a lista e lê o
// conteúdo por FileContents) e o contrário (a lista vira arquivos no FUSE,
// lidos do servidor sob demanda).
ZTEST(arquivos_pela_area_de_transferencia_nos_dois_sentidos) {
    resetServer();
    ClientObserver obs; // declarado antes: sobrevive à thread da sessão
    rdp::FreeRdpSession session;
    auto profile = testProfile();
    profile.redirectClipboard = true;
    ZCHECK(session.start(profile, obs.callbacks()));
    ZCHECK(obs.waitFor([&] { return obs.state == core::SessionState::Connected; }));
    ZCHECK(gServer.waitFor([] { return gServer.clipboardCapabilities && !gServer.clipboardLists.empty(); }));
    ZCHECK(obs.waitFor([&] { return obs.channels.clipboard; }));

    // Local -> remoto.
    const std::string localData = "Arquivo do Linux ç\r\nfim\r\n";
    // Nome com espaço e acento, codificado no URI como o Nautilus faz.
    const std::string localPath = std::string(std::getenv("TMPDIR")) + "/planilha de março.txt";
    {
        std::ofstream out(localPath, std::ios::binary);
        out << localData;
    }
    clipboard::ClipboardContent local;
    local.uriList = "file://" + std::string(std::getenv("TMPDIR")) + "/planilha%20de%20mar%C3%A7o.txt\r\n";
    session.setLocalClipboard(local);
    ZCHECK(gServer.waitFor([] { return !gServer.clientFileData.empty(); }));
    {
        const std::lock_guard<std::mutex> lock(gServer.mutex);
        ZCHECK_EQ(gServer.clientFileNames.size(), 1u);
        if (!gServer.clientFileNames.empty())
            ZCHECK_EQ(gServer.clientFileNames[0], std::string("planilha de março.txt"));
        ZCHECK_EQ(gServer.clientFileData, localData);
    }

    // Remoto -> local (precisa do FUSE; sem ele o Zenor nem oferece arquivos).
    int listsBefore = 0;
    {
        const std::lock_guard<std::mutex> lock(obs.mutex);
        listsBefore = obs.remoteFormatLists;
    }
    gServer.command = 4;
    ZCHECK(obs.waitFor([&] { return obs.remoteFormatLists > listsBefore; }));
    clipboard::RemoteClipboardFormats formats;
    {
        const std::lock_guard<std::mutex> lock(obs.mutex);
        formats = obs.remoteFormats;
    }
    if (!formats.files || ::access("/dev/fuse", R_OK | W_OK) != 0) {
        std::fprintf(stderr, "  (sem FUSE: arquivos do servidor não testados)\n");
    } else {
        const auto fetched =
            session.fetchRemoteClipboard(clipboard::ClipboardKind::Files, formats.serial, 10s);
        ZCHECK(fetched.has_value());
        if (fetched) {
            std::string uri = fetched->uriList;
            uri = uri.substr(0, uri.find_first_of("\r\n"));
            ZCHECK(uri.rfind("file://", 0) == 0);
            const std::string name = kServerFileName;
            ZCHECK(uri.size() > name.size() && uri.compare(uri.size() - name.size(), name.size(), name) == 0);
            std::ifstream in(uri.substr(std::strlen("file://")), std::ios::binary);
            const std::string read((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            ZCHECK_EQ(read, std::string(kServerFileData));
        }
    }
    session.stop();
}

// O cache persistente preparado pelo Zenor é lido pelo FreeRDP do sistema
// do mesmo jeito que o canal gráfico lê (rdpgfx_send_cache_offer), e um
// cache gravado pelo FreeRDP passa na validação sem perder entradas.
ZTEST(cache_persistente_compativel_com_o_freerdp) {
    const std::string file = std::string(std::getenv("HOME")) + "/bitmapcache/servidor.bmc";
    const auto readBack = [&](int& version, int& count) {
        rdpPersistentCache* pc = persistent_cache_new();
        const int rc = persistent_cache_open(pc, file.c_str(), FALSE, 3);
        version = persistent_cache_get_version(pc);
        count = persistent_cache_get_count(pc);
        persistent_cache_free(pc);
        return rc >= 1;
    };
    const auto writeEntries = [&](UINT32 version, int n) {
        rdpPersistentCache* pc = persistent_cache_new();
        bool ok = persistent_cache_open(pc, file.c_str(), TRUE, version) >= 1;
        std::vector<BYTE> pixels(64 * 64 * 4, 0x33);
        for (int i = 0; ok && i < n; ++i) {
            PERSISTENT_CACHE_ENTRY e = {};
            e.key64 = 0x1122334455667700ULL + static_cast<UINT64>(i);
            e.width = 64;
            e.height = 64;
            e.size = static_cast<UINT32>(pixels.size());
            e.data = pixels.data();
            ok = persistent_cache_write_entry(pc, &e) >= 1;
        }
        persistent_cache_free(pc);
        return ok;
    };
    int version = 0;
    int count = -1;

    // Primeira conexão: sem arquivo (o caso que derrubava a sessão).
    ZCHECK(core::preparePersistentBitmapCache(file));
    ZCHECK(readBack(version, count));
    ZCHECK_EQ(version, 3);
    ZCHECK_EQ(count, 0);

    // O canal gráfico grava o cache ao fechar: mantido na próxima conexão.
    ZCHECK(writeEntries(3, 2));
    ZCHECK(core::isValidBitmapCacheV3(file));
    ZCHECK(core::preparePersistentBitmapCache(file));
    ZCHECK(readBack(version, count));
    ZCHECK_EQ(count, 2);

    // O cache legado grava a versão 2 no mesmo arquivo: o canal gráfico a
    // recusaria, então vira um cache v3 vazio.
    ZCHECK(writeEntries(2, 1));
    ZCHECK(!core::isValidBitmapCacheV3(file));
    ZCHECK(core::preparePersistentBitmapCache(file));
    ZCHECK(readBack(version, count));
    ZCHECK_EQ(version, 3);
    ZCHECK_EQ(count, 0);
}

ZTEST(certificado_recusado) {
    resetServer();
    ClientObserver obs; // declarado antes: sobrevive à thread da sessão
    rdp::FreeRdpSession session;
    obs.decision = security::CertificateDecision::Reject;
    ZCHECK(session.start(testProfile(), obs.callbacks()));
    ZCHECK(obs.waitFor([&] { return obs.state == core::SessionState::Disconnected; }));
    {
        const std::lock_guard<std::mutex> lock(obs.mutex);
        ZCHECK(obs.category == core::FailureCategory::CertificateRejected);
    }
    session.stop();
}

ZTEST(seguranca_rdp_antiga_desligada_por_padrao) {
    resetServer();
    gServer.legacyOnly = true;
    ClientObserver obs; // declarado antes: sobrevive à thread da sessão
    rdp::FreeRdpSession session;
    ZCHECK(session.start(testProfile(), obs.callbacks()));
    ZCHECK(obs.waitFor([&] { return obs.state == core::SessionState::Disconnected; }));
    {
        const std::lock_guard<std::mutex> lock(obs.mutex);
        ZCHECK(obs.category == core::FailureCategory::LegacySecurityRequired);
        ZCHECK_EQ(obs.certificatePrompts, 0);
    }
    session.stop();

    // Com a permissão explícita, conecta.
    ClientObserver obs2;
    rdp::FreeRdpSession allowed;
    auto p = testProfile();
    p.allowLegacyRdpSecurity = true;
    ZCHECK(allowed.start(p, obs2.callbacks()));
    ZCHECK(obs2.waitFor([&] { return obs2.state == core::SessionState::Connected; }));
    allowed.stop();
    gServer.legacyOnly = false;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "uso: %s cert.pem key.pem\n", argv[0]);
        return 2;
    }
    gCertFile = argv[1];
    gKeyFile = argv[2];
    // Nada do teste vai para a configuração real do usuário (nem o ponto
    // de montagem da área de transferência de arquivos, que fica no TMPDIR).
    char tmpl[] = "/tmp/zenor-e2e-XXXXXX";
    if (const char* dir = mkdtemp(tmpl)) {
        setenv("XDG_CONFIG_HOME", dir, 1);
        setenv("HOME", dir, 1);
        setenv("TMPDIR", dir, 1);
    }
    // O log do FreeRDP passa pelo Zenor, como no aplicativo (CMP-03 o lê).
    rdp::installFreeRdpLogBridge();
    // Canais virtuais do servidor de teste.
    if (!WTSRegisterWtsApiFunctionTable(FreeRDP_InitWtsApi())) {
        std::fprintf(stderr, "não foi possível registrar a API de canais virtuais\n");
        return 1;
    }
    if (!gTestServer.start()) {
        std::fprintf(stderr, "não foi possível abrir o servidor de teste\n");
        return 1;
    }
    const int rc = ztest::runAll();
    gTestServer.stop();
    return rc;
}
