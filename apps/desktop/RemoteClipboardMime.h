#pragma once

#include "clipboard/ClipboardContent.h"

#include <QMimeData>

#include <map>
#include <memory>
#include <mutex>
#include <optional>

namespace zenor::rdp {
class IRdpSession;
}

// Fonte da área de transferência remota compartilhada entre a sessão e os
// QMimeData entregues ao sistema. A sessão pode acabar antes do conteúdo
// sair da área de transferência local: detach() corta o vínculo.
class RemoteClipboardSource {
  public:
    explicit RemoteClipboardSource(zenor::rdp::IRdpSession* session) : session_(session) {}
    void detach();
    std::optional<zenor::clipboard::ClipboardContent> fetch(zenor::clipboard::ClipboardKind kind,
                                                            std::uint64_t serial);

  private:
    std::mutex mutex_;
    zenor::rdp::IRdpSession* session_;
};

// Dados da área de transferência copiados no computador remoto. Como no
// MSTSC, só a lista de formatos chega na cópia; o conteúdo é buscado no
// servidor quando um aplicativo local cola (PRD CLP-02).
class RemoteMimeData : public QMimeData {
    Q_OBJECT

  public:
    RemoteMimeData(std::shared_ptr<RemoteClipboardSource> source,
                   const zenor::clipboard::RemoteClipboardFormats& formats);

    [[nodiscard]] QStringList formats() const override;
    [[nodiscard]] bool hasFormat(const QString& mimeType) const override;

  protected:
    [[nodiscard]] QVariant retrieveData(const QString& mimeType, QMetaType type) const override;

  private:
    const zenor::clipboard::ClipboardContent* content(zenor::clipboard::ClipboardKind kind) const;

    std::shared_ptr<RemoteClipboardSource> source_;
    zenor::clipboard::RemoteClipboardFormats formats_;
    mutable std::map<zenor::clipboard::ClipboardKind, std::optional<zenor::clipboard::ClipboardContent>>
        cache_;
};
