#include "rdp/CliprdrBridge.h"

#include "clipboard/HtmlFormat.h"
#include "core/RdpFile.h" // utilidades UTF-16LE <-> UTF-8

#include <freerdp/client/client_cliprdr_file.h>
#include <freerdp/client/cliprdr.h>
#include <freerdp/utils/cliprdr_utils.h>
#include <winpr/clipboard.h>

#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace zenor::rdp {

namespace {

using clipboard::ClipboardKind;

// Contexto do canal -> ponte. Não usamos context->custom: a camada de
// arquivos do FreeRDP o ocupa com o CliprdrFileContext, e ler ali uma
// CliprdrBridge fazia os callbacks chamarem ponteiros de função inválidos.
std::mutex& registryMutex() {
    static std::mutex m;
    return m;
}

std::unordered_map<CliprdrClientContext*, CliprdrBridge*>& registry() {
    static std::unordered_map<CliprdrClientContext*, CliprdrBridge*> r;
    return r;
}

void registerBridge(CliprdrClientContext* context, CliprdrBridge* bridge) {
    const std::lock_guard<std::mutex> lock(registryMutex());
    registry()[context] = bridge;
}

void unregisterBridge(CliprdrClientContext* context) {
    const std::lock_guard<std::mutex> lock(registryMutex());
    registry().erase(context);
}

CliprdrBridge* bridgeOf(CliprdrClientContext* context) {
    const std::lock_guard<std::mutex> lock(registryMutex());
    const auto it = registry().find(context);
    return it != registry().end() ? it->second : nullptr;
}

bool nameIs(const char* name, const char* expected) {
    return name != nullptr && std::strcmp(name, expected) == 0;
}

std::string normalizeCrlf(std::string_view utf8) {
    std::string out;
    out.reserve(utf8.size());
    for (std::size_t i = 0; i < utf8.size(); ++i) {
        if (utf8[i] == '\r' && i + 1 < utf8.size() && utf8[i + 1] == '\n')
            continue;
        out.push_back(utf8[i]);
    }
    return out;
}

std::string toCrlf(std::string_view text) {
    std::string out;
    out.reserve(text.size() + text.size() / 16);
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n' && (i == 0 || text[i - 1] != '\r'))
            out.push_back('\r');
        out.push_back(text[i]);
    }
    return out;
}

// Tempo máximo de um pedido sem resposta antes de ser descartado.
constexpr auto kStaleRequest = std::chrono::seconds(30);

} // namespace

struct CliprdrBridge::Detail {
    static UINT monitorReady(CliprdrClientContext* context, const CLIPRDR_MONITOR_READY* /*ready*/) {
        auto* bridge = bridgeOf(context);
        if (bridge == nullptr)
            return ERROR_INTERNAL_ERROR;
        const std::lock_guard<std::mutex> lock(bridge->mutex_);
        if (bridge->context_ != context)
            return ERROR_INTERNAL_ERROR;
        const UINT rc = bridge->sendClientCapabilities();
        if (rc != CHANNEL_RC_OK)
            return rc;
        bridge->monitorReady_ = true;
        if (bridge->onReady_)
            bridge->onReady_(true); // o servidor permitiu a área de transferência
        return bridge->sendFormatList();
    }

    static UINT serverCapabilities(CliprdrClientContext* context, const CLIPRDR_CAPABILITIES* capabilities) {
        auto* bridge = bridgeOf(context);
        if (bridge == nullptr)
            return CHANNEL_RC_OK;
        const std::lock_guard<std::mutex> lock(bridge->mutex_);
        if (bridge->fileContext_ == nullptr)
            return CHANNEL_RC_OK;
        const auto* set = capabilities->capabilitySets;
        for (UINT32 i = 0; i < capabilities->cCapabilitiesSets; ++i) {
            if (set[i].capabilitySetType == CB_CAPSTYPE_GENERAL) {
                const auto* general = reinterpret_cast<const CLIPRDR_GENERAL_CAPABILITY_SET*>(&set[i]);
                if (!cliprdr_file_context_remote_set_flags(bridge->fileContext_, general->generalFlags))
                    return ERROR_INTERNAL_ERROR;
            }
        }
        return CHANNEL_RC_OK;
    }

    static UINT serverFormatList(CliprdrClientContext* context, const CLIPRDR_FORMAT_LIST* formatList) {
        auto* bridge = bridgeOf(context);
        if (bridge == nullptr)
            return ERROR_INTERNAL_ERROR;
        const std::lock_guard<std::mutex> lock(bridge->mutex_);

        RemoteIds ids;
        std::uint32_t ansiText = 0;
        std::uint32_t dibV5 = 0;
        for (UINT32 i = 0; i < formatList->numFormats; ++i) {
            const auto& f = formatList->formats[i];
            if (f.formatId == CF_UNICODETEXT) {
                ids.text = f.formatId;
                ids.textUnicode = true;
            } else if (f.formatId == CF_TEXT) {
                ansiText = f.formatId;
            } else if (f.formatId == CF_DIB) {
                ids.image = f.formatId;
            } else if (f.formatId == CF_DIBV5) {
                dibV5 = f.formatId;
            } else if (nameIs(f.formatName, "HTML Format")) {
                ids.html = f.formatId;
            } else if (nameIs(f.formatName, "Rich Text Format")) {
                ids.rtf = f.formatId;
            } else if (nameIs(f.formatName, "FileGroupDescriptorW")) {
                ids.files = f.formatId;
            }
        }
        if (ids.text == 0 && ansiText != 0)
            ids.text = ansiText;
        if (ids.image == 0)
            ids.image = dibV5;
        if (ids.files != 0 && (bridge->fileContext_ == nullptr ||
                               !cliprdr_file_context_has_local_support(bridge->fileContext_)))
            ids.files = 0; // sem FUSE não há como entregar os arquivos

        if (bridge->fileContext_ != nullptr) {
            const UINT frc = cliprdr_file_context_notify_new_server_format_list(bridge->fileContext_);
            if (frc != CHANNEL_RC_OK)
                return frc;
        }

        // Protocolo: responder à lista antes de qualquer pedido de dados.
        CLIPRDR_FORMAT_LIST_RESPONSE response = {};
        response.common.msgFlags = CB_RESPONSE_OK;
        const UINT rc = context->ClientFormatListResponse(context, &response);
        if (rc != CHANNEL_RC_OK)
            return rc;

        // Uma nova cópia no remoto invalida os pedidos da lista anterior.
        bridge->failAll();
        bridge->remote_ = ids;
        ++bridge->serial_;

        clipboard::RemoteClipboardFormats formats;
        formats.text = ids.text != 0;
        formats.html = ids.html != 0;
        formats.rtf = ids.rtf != 0;
        formats.image = ids.image != 0;
        formats.files = ids.files != 0;
        formats.serial = bridge->serial_;
        if (bridge->onFormats_)
            bridge->onFormats_(formats);
        return CHANNEL_RC_OK;
    }

    static UINT serverFormatListResponse(CliprdrClientContext* /*context*/,
                                         const CLIPRDR_FORMAT_LIST_RESPONSE* /*response*/) {
        return CHANNEL_RC_OK;
    }

    // O servidor quer um dos nossos formatos (alguém colou no Windows).
    static UINT serverFormatDataRequest(CliprdrClientContext* context,
                                        const CLIPRDR_FORMAT_DATA_REQUEST* request) {
        auto* bridge = bridgeOf(context);
        if (bridge == nullptr)
            return ERROR_INTERNAL_ERROR;
        const std::lock_guard<std::mutex> lock(bridge->mutex_);
        const clipboard::ClipboardContent& local = bridge->localContent_;

        std::vector<BYTE> payload;
        switch (request->requestedFormatId) {
        case CF_UNICODETEXT: {
            const std::string utf16 = core::text::utf8ToUtf16Le(toCrlf(local.textUtf8));
            payload.assign(utf16.begin(), utf16.end());
            payload.push_back(0);
            payload.push_back(0);
            break;
        }
        case CF_TEXT: {
            const std::string crlf = toCrlf(local.textUtf8);
            payload.assign(crlf.begin(), crlf.end());
            payload.push_back(0);
            break;
        }
        case CF_DIB:
            payload.assign(local.dib.begin(), local.dib.end());
            break;
        case kLocalHtmlFormatId: {
            const std::string wrapped = clipboard::wrapCfHtml(local.htmlUtf8);
            payload.assign(wrapped.begin(), wrapped.end());
            payload.push_back(0);
            break;
        }
        case kLocalRtfFormatId:
            payload.assign(local.rtf.begin(), local.rtf.end());
            payload.push_back(0);
            break;
        case kLocalFileGroupFormatId: {
            // O winpr converte o text/uri-list numa lista de FILEDESCRIPTORW
            // (sem o contador); o Windows espera o CLIPRDR_FILELIST
            // ([MS-RDPECLIP] 2.2.5.2.3: contador + descritores), montado como
            // no xfreerdp. Os FileContents são servidos pelo
            // CliprdrFileContext (alimentado em sendFormatList).
            if (bridge->winprClipboard_ != nullptr && !local.uriList.empty()) {
                const UINT32 uriId = ClipboardGetFormatId(bridge->winprClipboard_, "text/uri-list");
                if (ClipboardSetData(bridge->winprClipboard_, uriId, local.uriList.c_str(),
                                     static_cast<UINT32>(local.uriList.size() + 1))) {
                    const UINT32 descriptorId =
                        ClipboardGetFormatId(bridge->winprClipboard_, "FileGroupDescriptorW");
                    UINT32 size = 0;
                    void* data = ClipboardGetData(bridge->winprClipboard_, descriptorId, &size);
                    const UINT32 count = static_cast<UINT32>(size / sizeof(FILEDESCRIPTORW));
                    BYTE* list = nullptr;
                    UINT32 listSize = 0;
                    if (data != nullptr && count > 0 && bridge->fileContext_ != nullptr &&
                        cliprdr_serialize_file_list_ex(
                            cliprdr_file_context_remote_get_flags(bridge->fileContext_),
                            static_cast<const FILEDESCRIPTORW*>(data), count, &list, &listSize) ==
                            CHANNEL_RC_OK &&
                        list != nullptr)
                        payload.assign(list, list + listSize);
                    free(list);
                    free(data);
                }
            }
            break;
        }
        default:
            break;
        }

        CLIPRDR_FORMAT_DATA_RESPONSE response = {};
        response.common.msgFlags = payload.empty() ? CB_RESPONSE_FAIL : CB_RESPONSE_OK;
        response.common.dataLen = static_cast<UINT32>(payload.size());
        response.requestedFormatData = payload.empty() ? nullptr : payload.data();
        const UINT rc = context->ClientFormatDataResponse(context, &response);
        std::fill(payload.begin(), payload.end(), 0);
        return rc;
    }

    // Chegou o formato pedido: converte, entrega e segue a fila.
    static UINT serverFormatDataResponse(CliprdrClientContext* context,
                                         const CLIPRDR_FORMAT_DATA_RESPONSE* response) {
        auto* bridge = bridgeOf(context);
        if (bridge == nullptr)
            return ERROR_INTERNAL_ERROR;
        const std::lock_guard<std::mutex> lock(bridge->mutex_);
        if (!bridge->inFlight_)
            return CHANNEL_RC_OK; // resposta fora de um pedido ativo
        Request current = std::move(*bridge->inFlight_);
        bridge->inFlight_.reset();

        Result result;
        const bool ok =
            (response->common.msgFlags & CB_RESPONSE_FAIL) == 0 && response->requestedFormatData != nullptr;
        if (ok) {
            const auto* data = reinterpret_cast<const char*>(response->requestedFormatData);
            const std::size_t len = response->common.dataLen;
            clipboard::ClipboardContent content;
            switch (current.kind) {
            case ClipboardKind::Text: {
                std::string utf8;
                if (bridge->remote_.textUnicode) {
                    std::string_view bytes(data, len - (len % 2));
                    while (bytes.size() >= 2 && bytes[bytes.size() - 1] == '\0' &&
                           bytes[bytes.size() - 2] == '\0')
                        bytes.remove_suffix(2);
                    utf8 = core::text::utf16LeToUtf8(bytes);
                } else {
                    utf8.assign(data, data + len);
                    while (!utf8.empty() && utf8.back() == '\0')
                        utf8.pop_back();
                }
                content.textUtf8 = normalizeCrlf(utf8);
                break;
            }
            case ClipboardKind::Html:
                content.htmlUtf8 = clipboard::unwrapCfHtml(std::string_view(data, len));
                break;
            case ClipboardKind::Rtf:
                content.rtf.assign(data, data + len);
                while (!content.rtf.empty() && content.rtf.back() == '\0')
                    content.rtf.pop_back();
                break;
            case ClipboardKind::Image:
                content.dib.assign(reinterpret_cast<const std::uint8_t*>(data),
                                   reinterpret_cast<const std::uint8_t*>(data) + len);
                break;
            case ClipboardKind::Files:
                // Entrega o CLIPRDR_FILELIST à camada de arquivos (monta os
                // arquivos virtuais via FUSE e aponta o winpr para eles), põe
                // a lista no clipboard do winpr e lê os URIs convertidos, como
                // o xfreerdp. Sem o SetData, o winpr devolvia a lista anterior.
                if (bridge->fileContext_ != nullptr && bridge->winprClipboard_ != nullptr &&
                    cliprdr_file_context_update_server_data(bridge->fileContext_, bridge->winprClipboard_,
                                                            data, len) &&
                    ClipboardSetData(bridge->winprClipboard_,
                                     ClipboardGetFormatId(bridge->winprClipboard_, "FileGroupDescriptorW"),
                                     data, static_cast<UINT32>(len))) {
                    const UINT32 uriId = ClipboardGetFormatId(bridge->winprClipboard_, "text/uri-list");
                    UINT32 size = 0;
                    void* uris = ClipboardGetData(bridge->winprClipboard_, uriId, &size);
                    if (uris != nullptr) {
                        const auto* text = static_cast<const char*>(uris);
                        std::size_t n = size;
                        while (n > 0 && text[n - 1] == '\0')
                            --n;
                        content.uriList.assign(text, text + n);
                        free(uris);
                    }
                }
                break;
            }
            if (!content.empty())
                result = std::move(content);
        }
        current.promise->set_value(std::move(result));
        bridge->pump();
        return CHANNEL_RC_OK;
    }
};

CliprdrBridge::~CliprdrBridge() {
    detach();
}

bool CliprdrBridge::attached() {
    const std::lock_guard<std::mutex> lock(mutex_);
    return context_ != nullptr;
}

void CliprdrBridge::attach(CliprdrClientContext* context, FormatsSink onFormats, ReadySink onReady) {
    const std::lock_guard<std::mutex> lock(mutex_);
    // Um canal novo sem o aviso de fim do anterior. O contexto anterior
    // ainda existe: o FreeRDP só libera os canais em
    // freerdp_client_context_free, sempre depois do detach de stop().
    if (context_ != nullptr)
        detachLocked();

    // Camada de arquivos do FreeRDP: registra os callbacks de FileContents
    // e de trava no canal, ocupa context->custom e gerencia o FUSE para
    // colar arquivos remotos localmente. Fica pronta antes dos nossos
    // callbacks, que a usam.
    winprClipboard_ = ClipboardCreate();
    fileContext_ = cliprdr_file_context_new(this);
    // set_locally_available: sem ela, cliprdr_file_context_current_flags()
    // devolve 0, as capacidades do cliente não anunciam
    // CB_STREAM_FILECLIP_ENABLED e o Windows desliga a cópia de arquivos nos
    // dois sentidos (só o texto passa).
    if (fileContext_ != nullptr && (!cliprdr_file_context_init(fileContext_, context) ||
                                    !cliprdr_file_context_set_locally_available(fileContext_, TRUE))) {
        // init pode ter instalado callbacks e custom antes de falhar.
        (void)cliprdr_file_context_uninit(fileContext_, context);
        context->ServerLockClipboardData = nullptr;
        context->ServerUnlockClipboardData = nullptr;
        context->ServerFileContentsRequest = nullptr;
        context->ServerFileContentsResponse = nullptr;
        context->custom = nullptr;
        cliprdr_file_context_free(fileContext_);
        fileContext_ = nullptr;
    }

    context_ = context;
    onFormats_ = std::move(onFormats);
    onReady_ = std::move(onReady);
    registerBridge(context, this);
    context->MonitorReady = Detail::monitorReady;
    context->ServerCapabilities = Detail::serverCapabilities;
    context->ServerFormatList = Detail::serverFormatList;
    context->ServerFormatListResponse = Detail::serverFormatListResponse;
    context->ServerFormatDataRequest = Detail::serverFormatDataRequest;
    context->ServerFormatDataResponse = Detail::serverFormatDataResponse;
}

void CliprdrBridge::detach() {
    const std::lock_guard<std::mutex> lock(mutex_);
    detachLocked();
}

// O FreeRDP encerra a thread do canal (CHANNEL_EVENT_DISCONNECTED) antes de
// avisar o fim do canal: nenhum callback roda durante o detach.
void CliprdrBridge::detachLocked() {
    failAll();
    if (context_ != nullptr) {
        unregisterBridge(context_);
        context_->MonitorReady = nullptr;
        context_->ServerCapabilities = nullptr;
        context_->ServerFormatList = nullptr;
        context_->ServerFormatListResponse = nullptr;
        context_->ServerFormatDataRequest = nullptr;
        context_->ServerFormatDataResponse = nullptr;
    }
    if (fileContext_ != nullptr) {
        if (context_ != nullptr)
            (void)cliprdr_file_context_uninit(fileContext_, context_);
        cliprdr_file_context_free(fileContext_);
        fileContext_ = nullptr;
    }
    if (winprClipboard_ != nullptr) {
        ClipboardDestroy(winprClipboard_);
        winprClipboard_ = nullptr;
    }
    if (context_ != nullptr)
        context_->custom = nullptr;
    const bool wasAttached = context_ != nullptr;
    context_ = nullptr;
    monitorReady_ = false;
    if (wasAttached && onReady_)
        onReady_(false);
    onFormats_ = nullptr;
    onReady_ = nullptr;
    remote_ = {};
}

void CliprdrBridge::failAll() {
    if (inFlight_) {
        inFlight_->promise->set_value(std::nullopt);
        inFlight_.reset();
    }
    for (auto& r : queue_)
        r.promise->set_value(std::nullopt);
    queue_.clear();
}

std::uint32_t CliprdrBridge::sendClientCapabilities() {
    CLIPRDR_GENERAL_CAPABILITY_SET generalSet = {};
    generalSet.capabilitySetType = CB_CAPSTYPE_GENERAL;
    generalSet.capabilitySetLength = CB_CAPSTYPE_GENERAL_LEN;
    generalSet.version = CB_CAPS_VERSION_2;
    generalSet.generalFlags = CB_USE_LONG_FORMAT_NAMES;
    if (fileContext_ != nullptr)
        generalSet.generalFlags |= cliprdr_file_context_current_flags(fileContext_);

    CLIPRDR_CAPABILITIES capabilities = {};
    capabilities.cCapabilitiesSets = 1;
    capabilities.capabilitySets = reinterpret_cast<CLIPRDR_CAPABILITY_SET*>(&generalSet);
    return context_->ClientCapabilities(context_, &capabilities);
}

std::uint32_t CliprdrBridge::sendFormatList() {
    const clipboard::ClipboardContent& local = localContent_;

    CLIPRDR_FORMAT formats[6] = {};
    char htmlName[] = "HTML Format";
    char rtfName[] = "Rich Text Format";
    char fileGroupName[] = "FileGroupDescriptorW";
    UINT32 count = 0;
    if (local.hasText()) {
        formats[count++].formatId = CF_UNICODETEXT;
        formats[count++].formatId = CF_TEXT;
    }
    if (local.hasHtml()) {
        formats[count].formatId = kLocalHtmlFormatId;
        formats[count++].formatName = htmlName;
    }
    if (local.hasRtf()) {
        formats[count].formatId = kLocalRtfFormatId;
        formats[count++].formatName = rtfName;
    }
    if (local.hasImage())
        formats[count++].formatId = CF_DIB;
    if (local.hasFiles() && fileContext_ != nullptr) {
        // Registra a lista local na camada de arquivos (serve FileContents)
        // e anuncia o formato de grupo de arquivos ao servidor.
        const UINT rc = cliprdr_file_context_notify_new_client_format_list(fileContext_);
        if (rc == CHANNEL_RC_OK && cliprdr_file_context_update_client_data(
                                       fileContext_, local.uriList.c_str(), local.uriList.size())) {
            formats[count].formatId = kLocalFileGroupFormatId;
            formats[count++].formatName = fileGroupName;
        }
    }

    // [MS-RDPECLIP] 2.2.3.1: msgFlags da Format List é 0 (o FreeRDP avisa
    // "invalid flags" com CB_RESPONSE_OK, que é só de respostas).
    CLIPRDR_FORMAT_LIST list = {};
    list.common.msgFlags = 0;
    list.numFormats = count;
    list.formats = count > 0 ? formats : nullptr;
    return context_->ClientFormatList(context_, &list);
}

void CliprdrBridge::setLocalContent(clipboard::ClipboardContent content) {
    const std::lock_guard<std::mutex> lock(mutex_);
    localContent_ = std::move(content);
    if (context_ != nullptr && monitorReady_)
        (void)sendFormatList();
}

void CliprdrBridge::requestRemote(clipboard::ClipboardKind kind, std::uint64_t serial, Promise promise) {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::uint32_t formatId = 0;
    switch (kind) {
    case ClipboardKind::Text:
        formatId = remote_.text;
        break;
    case ClipboardKind::Html:
        formatId = remote_.html;
        break;
    case ClipboardKind::Rtf:
        formatId = remote_.rtf;
        break;
    case ClipboardKind::Image:
        formatId = remote_.image;
        break;
    case ClipboardKind::Files:
        formatId = remote_.files;
        break;
    }
    if (context_ == nullptr || serial != serial_ || formatId == 0) {
        promise->set_value(std::nullopt);
        return;
    }
    queue_.push_back({kind, formatId, std::move(promise), {}});
    pump();
}

void CliprdrBridge::pump() {
    const auto now = std::chrono::steady_clock::now();
    if (inFlight_ && now - inFlight_->sentAt > kStaleRequest) {
        inFlight_->promise->set_value(std::nullopt); // o servidor não respondeu
        inFlight_.reset();
    }
    if (inFlight_ || queue_.empty() || context_ == nullptr)
        return;
    Request next = std::move(queue_.front());
    queue_.pop_front();
    next.sentAt = now;
    CLIPRDR_FORMAT_DATA_REQUEST request = {};
    request.requestedFormatId = next.formatId;
    inFlight_ = std::move(next);
    if (context_->ClientFormatDataRequest(context_, &request) != CHANNEL_RC_OK) {
        inFlight_->promise->set_value(std::nullopt);
        inFlight_.reset();
        pump();
    }
}

} // namespace zenor::rdp
