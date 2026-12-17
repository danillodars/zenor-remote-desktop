#pragma once

#include "clipboard/ClipboardContent.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

typedef struct s_cliprdr_client_context CliprdrClientContext;
typedef struct cliprdr_file_context CliprdrFileContext;
typedef struct s_wClipboard wClipboard;

namespace zenor::rdp {

// Ponte da área de transferência (canal cliprdr): texto Unicode, HTML
// (CF_HTML), RTF, imagens (CF_DIB/CF_DIBV5) e arquivos (FileGroupDescriptorW
// via CliprdrFileContext do FreeRDP; colar remoto->local usa FUSE).
//
// Remoto -> local é sob demanda, como no MSTSC (PRD CLP-02): a lista de
// formatos do servidor só é repassada à GUI; os dados de um formato são
// pedidos quando um aplicativo local cola (requestRemote).
//
// Threading: os callbacks do canal rodam na thread própria do cliprdr do
// FreeRDP; setLocalContent/requestRemote e attach/detach rodam na thread da
// sessão (detach também na da GUI, depois que a sessão terminou). Todo o
// estado fica sob 'mutex_'.
//
// context->custom pertence à camada de arquivos do FreeRDP
// (cliprdr_file_context_init grava nele o CliprdrFileContext); os
// callbacks encontram a ponte por um registro próprio, nunca por custom.
class CliprdrBridge {
  public:
    using FormatsSink = std::function<void(const clipboard::RemoteClipboardFormats&)>;
    using ReadySink = std::function<void(bool ready)>;
    using Result = std::optional<clipboard::ClipboardContent>;
    using Promise = std::shared_ptr<std::promise<Result>>;

    CliprdrBridge() = default;
    ~CliprdrBridge();
    CliprdrBridge(const CliprdrBridge&) = delete;
    CliprdrBridge& operator=(const CliprdrBridge&) = delete;

    void attach(CliprdrClientContext* context, FormatsSink onFormats, ReadySink onReady);
    void detach();
    [[nodiscard]] bool attached();

    // Anuncia ao servidor os formatos disponíveis localmente. Antes do
    // Monitor Ready só guarda: a lista vai junto com a resposta a ele.
    void setLocalContent(clipboard::ClipboardContent content);

    // Pede ao servidor os dados de um formato anunciado na lista 'serial'.
    // A promessa é cumprida com nullopt se a lista mudou, o formato não
    // existe, o servidor recusou ou o canal fechou.
    void requestRemote(clipboard::ClipboardKind kind, std::uint64_t serial, Promise promise);

    struct Detail; // callbacks do canal (definidos no .cpp)

  private:
    friend struct Detail;

    // Ids que atribuímos aos formatos nomeados na nossa lista.
    static constexpr std::uint32_t kLocalHtmlFormatId = 0xC001;
    static constexpr std::uint32_t kLocalFileGroupFormatId = 0xC002;
    static constexpr std::uint32_t kLocalRtfFormatId = 0xC003;

    struct RemoteIds {
        std::uint32_t text = 0; // CF_UNICODETEXT ou CF_TEXT
        bool textUnicode = false;
        std::uint32_t html = 0;
        std::uint32_t rtf = 0;
        std::uint32_t image = 0;
        std::uint32_t files = 0;
    };

    struct Request {
        clipboard::ClipboardKind kind;
        std::uint32_t formatId;
        Promise promise;
        std::chrono::steady_clock::time_point sentAt;
    };

    // Auxiliares: chamados com 'mutex_' já travado.
    std::uint32_t sendClientCapabilities();
    std::uint32_t sendFormatList();
    void pump(); // envia o próximo pedido se não houver um em andamento
    void failAll();
    void detachLocked();

    std::mutex mutex_;
    CliprdrClientContext* context_ = nullptr;
    bool monitorReady_ = false; // o servidor já aceita a lista de formatos
    CliprdrFileContext* fileContext_ = nullptr;
    wClipboard* winprClipboard_ = nullptr;
    FormatsSink onFormats_;
    ReadySink onReady_;
    clipboard::ClipboardContent localContent_;

    RemoteIds remote_;
    std::uint64_t serial_ = 0;
    std::deque<Request> queue_;
    std::optional<Request> inFlight_;
};

} // namespace zenor::rdp
