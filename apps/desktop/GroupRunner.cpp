#include "GroupRunner.h"

#include "terminal/TerminalText.h"

#include <QCoreApplication>
#include <QLocale>
#include <QMetaObject>
#include <QPointer>

#include <algorithm>
#include <atomic>
#include <map>

using namespace zenor::ssh;

namespace {
constexpr std::size_t kMaxOutput = 256 * 1024;
}

GroupRunner::GroupRunner(Resolver resolver, CredentialVault* vault, QObject* parent)
    : QAbstractListModel(parent), resolver_(std::move(resolver)), vault_(vault) {}

GroupRunner::~GroupRunner() = default;

int GroupRunner::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

QHash<int, QByteArray> GroupRunner::roleNames() const {
    return {{NameRole, "name"},
            {StateRole, "state"},
            {StatusTextRole, "statusText"},
            {DurationRole, "duration"},
            {OutputRole, "output"}};
}

// Sem sequências de terminal: é texto para ler e comparar.
QString GroupRunner::outputText(const Row& r) {
    zenor::terminal::PlainTextFilter filter;
    QString text = QString::fromStdString(filter.feed(*r.output));
    while (text.endsWith(QLatin1Char('\n')) || text.endsWith(QLatin1Char('\r')))
        text.chop(1);
    return text;
}

QVariant GroupRunner::data(const QModelIndex& index, int role) const {
    if (index.row() < 0 || index.row() >= count())
        return {};
    const auto& r = *rows_[static_cast<std::size_t>(index.row())];
    switch (role) {
    case NameRole:
        return QString::fromStdString(r.name);
    case StateRole:
        switch (r.state) {
        case State::Waiting:
            return QStringLiteral("waiting");
        case State::Running:
            return QStringLiteral("running");
        case State::Ok:
            return QStringLiteral("ok");
        case State::Failed:
            return QStringLiteral("failed");
        case State::Unreachable:
            return QStringLiteral("unreachable");
        case State::Timeout:
            return QStringLiteral("timeout");
        case State::Canceled:
            return QStringLiteral("canceled");
        }
        return {};
    case StatusTextRole:
        switch (r.state) {
        case State::Waiting:
            return tr("Esperando");
        case State::Running:
            return tr("Rodando");
        case State::Ok:
            return tr("Deu certo");
        case State::Failed:
            return r.problem.isEmpty() ? tr("Falhou com o código %1").arg(r.status) : r.problem;
        case State::Unreachable:
            return tr("Sem conexão: %1").arg(r.problem);
        case State::Timeout:
            return tr("Passou do tempo máximo");
        case State::Canceled:
            return tr("Cancelado");
        }
        return {};
    case DurationRole:
        return r.state == State::Waiting || r.state == State::Running
                   ? QString()
                   : tr("%1 s").arg(QLocale().toString(static_cast<double>(r.durationMs) / 1000.0, 'f', 1));
    case OutputRole:
        return outputText(r);
    default:
        return {};
    }
}

int GroupRunner::finished() const {
    return static_cast<int>(std::count_if(rows_.begin(), rows_.end(), [](const auto& r) {
        return r->state != State::Waiting && r->state != State::Running;
    }));
}

int GroupRunner::failed() const {
    return finished() - static_cast<int>(std::count_if(rows_.begin(), rows_.end(),
                                                       [](const auto& r) { return r->state == State::Ok; }));
}

QVariantList GroupRunner::answers() const {
    struct Answer {
        QStringList names;
        bool ok = false;
        QString output;
    };
    std::vector<Answer> all;
    std::map<std::pair<int, QString>, std::size_t> known;
    for (const auto& r : rows_) {
        if (r->state != State::Ok && r->state != State::Failed)
            continue;
        const QString output = r->problem.isEmpty() ? outputText(*r) : r->problem;
        const auto [it, added] = known.try_emplace({r->status, output}, all.size());
        if (added)
            all.push_back({{}, r->state == State::Ok, output});
        all[it->second].names << QString::fromStdString(r->name);
    }
    std::stable_sort(all.begin(), all.end(),
                     [](const auto& a, const auto& b) { return a.names.size() > b.names.size(); });
    QVariantList out;
    for (const auto& a : all)
        out << QVariantMap{{"count", a.names.size()}, {"names", a.names}, {"ok", a.ok}, {"output", a.output}};
    return out;
}

void GroupRunner::changed(std::size_t row) {
    const auto i = index(static_cast<int>(row));
    emit dataChanged(i, i);
    emit progressChanged();
}

void GroupRunner::run(const QStringList& connections, const QString& command, int limit, int timeoutSeconds) {
    cancel();
    ++run_;
    command_ = command;
    limit_ = std::clamp(limit, 1, 50);
    timeoutSeconds_ = std::clamp(timeoutSeconds, 1, 3600);
    beginResetModel();
    rows_.clear();
    for (const auto& name : connections) {
        auto r = std::make_unique<Row>();
        r->name = name.toStdString();
        r->output = std::make_shared<std::string>();
        rows_.push_back(std::move(r));
    }
    endResetModel();
    emit progressChanged();
    pump();
}

void GroupRunner::pump() {
    int active = static_cast<int>(
        std::count_if(rows_.begin(), rows_.end(), [](const auto& r) { return r->state == State::Running; }));
    for (std::size_t i = 0; i < rows_.size() && active < limit_; ++i) {
        if (rows_[i]->state != State::Waiting)
            continue;
        start(i);
        if (rows_[i]->state == State::Running)
            ++active;
    }
}

void GroupRunner::start(std::size_t row) {
    auto& r = *rows_[row];
    r.state = State::Running;
    r.clock.start();
    auto setup = resolver_(r.name);
    if (!setup) {
        finish(row, State::Unreachable, 0, tr("a conexão não existe mais"));
        return;
    }
    setup->batch = true;
    setup->profile.x11 = false;
    setup->profile.agentForwarding = false;
    r.link = std::make_unique<SshLink>();
    r.link->configure(std::move(*setup), vault_);
    auto* link = r.link.get();
    const quint64 run = run_;

    r.timeout = std::make_unique<QTimer>();
    r.timeout->setSingleShot(true);
    connect(r.timeout.get(), &QTimer::timeout, this, [this, run, row] {
        if (run == run_)
            finish(row, State::Timeout, 0, {});
    });
    r.timeout->start(timeoutSeconds_ * 1000);

    connect(link, &SshLink::closed, this, [this, run, row, link](bool) {
        if (run != run_ || rows_[row]->state != State::Running)
            return;
        finish(row, State::Unreachable, 0, link->errorTitle());
    });
    connect(link, &SshLink::opened, this, [this, run, row, link] {
        if (run != run_ || rows_[row]->state != State::Running)
            return;
        // A saída é escrita na thread da conexão e lida aqui só no fim.
        const auto output = std::make_shared<std::string>();
        const auto done = [guard = QPointer<SshLink>(link), self = this, run, row, output](int status,
                                                                                           bool opened) {
            // 'guard' é conferido na thread da interface.
            QMetaObject::invokeMethod(
                qApp,
                [=] {
                    if (!guard || run != self->run_ || self->rows_[row]->link.get() != guard.data())
                        return;
                    self->rows_[row]->output = output;
                    if (!opened)
                        self->finish(row, State::Failed, -1,
                                     tr("O servidor não aceitou executar o comando."));
                    else if (status < 0)
                        self->finish(row, State::Failed, status, tr("O comando foi interrompido."));
                    else
                        self->finish(row, status == 0 ? State::Ok : State::Failed, status, {});
                },
                Qt::QueuedConnection);
        };
        ChannelEvents e;
        e.opened = [done](bool ok, const std::string&) {
            if (!ok)
                done(-1, false);
        };
        e.data = [output](std::string_view data, bool) {
            if (output->size() < kMaxOutput)
                output->append(data.substr(0, kMaxOutput - output->size()));
        };
        e.closed = [done](int status) { done(status, true); };
        // Sem entrada: um comando que pergunta algo recebe o fim e termina.
        link->post(
            [command = command_.toStdString(), e](SshConnection& c) { c.sendEof(c.exec(command, e)); });
    });
    changed(row);
    link->open();
}

void GroupRunner::finish(std::size_t row, State state, int status, const QString& problem) {
    auto& r = *rows_[row];
    r.state = state;
    r.status = status;
    r.problem = problem;
    r.durationMs = r.clock.isValid() ? r.clock.elapsed() : 0;
    if (auto* timer = r.timeout.release()) {
        timer->stop();
        timer->deleteLater();
    }
    if (auto* link = r.link.release()) {
        disconnect(link, nullptr, this, nullptr);
        link->close();
        link->deleteLater();
    }
    changed(row);
    QMetaObject::invokeMethod(this, [this] { pump(); }, Qt::QueuedConnection);
}

void GroupRunner::cancel() {
    // Os que esperam primeiro, para nenhum começar.
    for (const State state : {State::Waiting, State::Running})
        for (std::size_t i = 0; i < rows_.size(); ++i)
            if (rows_[i]->state == state)
                finish(i, State::Canceled, 0, {});
}

void GroupRunner::retryFailed() {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        auto& r = *rows_[i];
        if (r.state == State::Ok || r.state == State::Waiting || r.state == State::Running)
            continue;
        r.state = State::Waiting;
        r.problem.clear();
        r.output = std::make_shared<std::string>();
        changed(i);
    }
    pump();
}

void GroupRunner::clear() {
    cancel();
    ++run_;
    beginResetModel();
    rows_.clear();
    endResetModel();
    emit progressChanged();
}
