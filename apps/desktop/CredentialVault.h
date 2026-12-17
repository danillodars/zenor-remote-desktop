#pragma once

#include "security/ICredentialStore.h"

#include <QObject>
#include <QString>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>

// O cofre de credenciais visto pela interface. Cada consulta ao cofre roda
// um processo e pode esperar o usuário desbloquear o chaveiro: tudo acontece
// numa thread própria, uma operação por vez e na ordem dos pedidos, e a
// resposta volta à thread da GUI. A interface nunca espera.
//
// Aqui só ficam em memória os nomes de usuário das credenciais salvas
// (para o ícone de senha salva); a senha é lida na hora de conectar.
class CredentialVault : public QObject {
    Q_OBJECT

  public:
    // Apaga a senha da memória quando a última referência some.
    using Credential = std::shared_ptr<const zenor::security::StoredCredential>;

    explicit CredentialVault(std::unique_ptr<zenor::security::ICredentialStore> store,
                             QObject* parent = nullptr);
    // Termina o que está sendo gravado ou apagado (até kShutdownGrace) e
    // cancela o resto.
    ~CredentialVault() override;

    // Falso até a sondagem inicial responder (availableChanged).
    [[nodiscard]] bool available() const { return available_; }
    // A sondagem já respondeu que não há cofre.
    [[nodiscard]] bool unavailable() const { return probed_ && !available_; }

    // Usuário da credencial salva, pelo que já se sabe; vazio = sem
    // credencial, ou ainda não consultada (ver query).
    [[nodiscard]] std::optional<QString> savedUser(const std::string& target) const;
    // Consulta em segundo plano se há credencial; 'refresh' consulta de novo
    // o que já se sabe. Uma mudança emite changed().
    void query(const std::string& target, bool refresh = false);

    // As respostas chegam sempre depois, na thread da GUI, e só enquanto
    // este objeto existe. lookup: nulo se não há credencial.
    void lookup(const std::string& target, std::function<void(Credential)> done);
    void store(const std::string& target, const std::string& username, const std::string& secret,
               std::function<void(bool)> done = {});
    void erase(const std::string& target);

  signals:
    void availableChanged();
    void changed(); // o que savedUser() responde mudou

  private:
    struct Task {
        std::function<void()> run;
        bool mustFinish = false; // gravar e apagar valem mesmo com o programa fechando
    };
    void enqueue(Task task);
    void work();
    void remember(const std::string& target, std::optional<QString> user);

    std::unique_ptr<zenor::security::ICredentialStore> store_;

    // Só na thread da GUI.
    bool probed_ = false;
    bool available_ = false;
    std::map<std::string, std::optional<QString>> users_;
    std::set<std::string> pending_;

    std::mutex mutex_;
    std::condition_variable wake_; // há tarefa, ou o fim
    std::condition_variable idle_; // uma tarefa terminou
    std::deque<Task> tasks_;
    int unfinished_ = 0; // tarefas mustFinish na fila ou em andamento
    bool stopping_ = false;
    std::thread worker_;
};
