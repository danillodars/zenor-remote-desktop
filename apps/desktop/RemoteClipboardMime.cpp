#include "RemoteClipboardMime.h"

#include "clipboard/DibFormat.h"
#include "rdp/IRdpSession.h"

#include <QBuffer>
#include <QImage>
#include <QUrl>

using zenor::clipboard::ClipboardKind;

void RemoteClipboardSource::detach() {
    const std::lock_guard<std::mutex> lock(mutex_);
    session_ = nullptr;
}

std::optional<zenor::clipboard::ClipboardContent> RemoteClipboardSource::fetch(ClipboardKind kind,
                                                                               std::uint64_t serial) {
    using namespace std::chrono_literals;
    const std::lock_guard<std::mutex> lock(mutex_);
    if (session_ == nullptr)
        return std::nullopt;
    // Imagens e listas de arquivos grandes demoram mais em redes lentas.
    const auto timeout = kind == ClipboardKind::Image   ? 15000ms
                         : kind == ClipboardKind::Files ? 10000ms
                                                        : 5000ms;
    return session_->fetchRemoteClipboard(kind, serial, timeout);
}

RemoteMimeData::RemoteMimeData(std::shared_ptr<RemoteClipboardSource> source,
                               const zenor::clipboard::RemoteClipboardFormats& formats)
    : source_(std::move(source)), formats_(formats) {}

QStringList RemoteMimeData::formats() const {
    QStringList out;
    if (formats_.files)
        out << QStringLiteral("text/uri-list") << QStringLiteral("x-special/gnome-copied-files");
    if (formats_.html)
        out << QStringLiteral("text/html");
    if (formats_.rtf)
        out << QStringLiteral("text/rtf") << QStringLiteral("application/rtf");
    if (formats_.image)
        out << QStringLiteral("application/x-qt-image") << QStringLiteral("image/png")
            << QStringLiteral("image/bmp");
    if (formats_.text)
        out << QStringLiteral("text/plain") << QStringLiteral("text/plain;charset=utf-8");
    return out;
}

bool RemoteMimeData::hasFormat(const QString& mimeType) const {
    return formats().contains(mimeType);
}

const zenor::clipboard::ClipboardContent* RemoteMimeData::content(ClipboardKind kind) const {
    auto it = cache_.find(kind);
    if (it == cache_.end())
        it = cache_.emplace(kind, source_->fetch(kind, formats_.serial)).first;
    return it->second ? &*it->second : nullptr;
}

QVariant RemoteMimeData::retrieveData(const QString& mimeType, QMetaType type) const {
    if (mimeType.startsWith(QLatin1String("text/plain")) && formats_.text) {
        if (const auto* c = content(ClipboardKind::Text))
            return type.id() == QMetaType::QByteArray ? QVariant(QByteArray::fromStdString(c->textUtf8))
                                                      : QVariant(QString::fromStdString(c->textUtf8));
    } else if (mimeType == QLatin1String("text/html") && formats_.html) {
        if (const auto* c = content(ClipboardKind::Html))
            return type.id() == QMetaType::QByteArray ? QVariant(QByteArray::fromStdString(c->htmlUtf8))
                                                      : QVariant(QString::fromStdString(c->htmlUtf8));
    } else if ((mimeType == QLatin1String("text/rtf") || mimeType == QLatin1String("application/rtf")) &&
               formats_.rtf) {
        if (const auto* c = content(ClipboardKind::Rtf))
            return QByteArray::fromStdString(c->rtf);
    } else if (formats_.image && (mimeType == QLatin1String("application/x-qt-image") ||
                                  mimeType.startsWith(QLatin1String("image/")))) {
        if (const auto* c = content(ClipboardKind::Image)) {
            const auto bmp = zenor::clipboard::dibToBmp(c->dib);
            const QImage image = QImage::fromData(bmp.data(), static_cast<int>(bmp.size()), "BMP");
            if (image.isNull())
                return {};
            if (mimeType == QLatin1String("application/x-qt-image"))
                return image;
            QByteArray bytes;
            QBuffer buffer(&bytes);
            buffer.open(QIODevice::WriteOnly);
            image.save(&buffer, mimeType == QLatin1String("image/bmp") ? "BMP" : "PNG");
            return bytes;
        }
    } else if (formats_.files && (mimeType == QLatin1String("text/uri-list") ||
                                  mimeType == QLatin1String("x-special/gnome-copied-files"))) {
        if (const auto* c = content(ClipboardKind::Files)) {
            QList<QUrl> urls;
            for (const auto& line : QString::fromStdString(c->uriList).split('\n', Qt::SkipEmptyParts))
                if (const QString t = line.trimmed(); !t.isEmpty())
                    urls << QUrl(t);
            if (mimeType == QLatin1String("x-special/gnome-copied-files")) {
                QByteArray out = "copy";
                for (const auto& u : urls)
                    out += '\n' + u.toEncoded();
                return out;
            }
            if (type.id() == QMetaType::QVariantList) {
                QVariantList list;
                for (const auto& u : urls)
                    list << u;
                return list;
            }
            QByteArray out;
            for (const auto& u : urls)
                out += u.toEncoded() + "\r\n";
            return out;
        }
    }
    return {};
}
