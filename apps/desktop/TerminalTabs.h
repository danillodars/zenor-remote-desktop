#pragma once

#include "TerminalSession.h"
#include "ssh/SavedItems.h"

#include <QAbstractListModel>
#include <QStringList>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <vector>

// As abas de uma janela de terminais (PRD SSH, 7.3): ordem, divisão em até
// quatro terminais, digitação em vários terminais e gravação de macro. Não é
// dona das sessões: uma aba passa de uma janela a outra sem cair.
class TerminalTabs : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int currentIndex READ currentIndex NOTIFY panesChanged)
    Q_PROPERTY(TerminalSession* current READ current NOTIFY panesChanged)
    Q_PROPERTY(int layout READ layout WRITE setLayout NOTIFY panesChanged)
    Q_PROPERTY(QVariantList panes READ panes NOTIFY panesChanged) // TerminalSession ou nulo
    Q_PROPERTY(int focusedPane READ focusedPane WRITE setFocusedPane NOTIFY panesChanged)
    Q_PROPERTY(bool multiExec READ multiExec WRITE setMultiExec NOTIFY multiExecChanged)
    Q_PROPERTY(int participants READ participants NOTIFY multiExecChanged)
    Q_PROPERTY(bool recording READ recording NOTIFY recordingChanged)
    Q_PROPERTY(bool recordingPaused READ recordingPaused NOTIFY recordingChanged)
    Q_PROPERTY(int activeCount READ activeCount NOTIFY activeCountChanged)
    // A conexão que está perguntando algo, a da aba atual primeiro; ou nulo.
    Q_PROPERTY(SshLink* promptLink READ promptLink NOTIFY promptLinkChanged)

  public:
    enum Layout { Single = 0, SideBySide = 1, Stacked = 2, Grid = 3 };
    Q_ENUM(Layout)
    enum Roles { SessionRole = Qt::UserRole + 1, ShownRole };

    explicit TerminalTabs(QObject* parent = nullptr);
    ~TerminalTabs() override;

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] int count() const { return static_cast<int>(sessions_.size()); }
    [[nodiscard]] TerminalSession* current() const;
    [[nodiscard]] int currentIndex() const { return indexOf(current()); }
    [[nodiscard]] int layout() const { return layout_; }
    void setLayout(int layout);
    [[nodiscard]] QVariantList panes() const;
    [[nodiscard]] int focusedPane() const { return focused_; }
    void setFocusedPane(int pane);
    [[nodiscard]] bool multiExec() const { return multiExec_; }
    void setMultiExec(bool on);
    [[nodiscard]] int participants() const { return static_cast<int>(receivers().size()); }
    [[nodiscard]] bool recording() const { return recording_; }
    [[nodiscard]] bool recordingPaused() const { return recording_ && paused_; }
    [[nodiscard]] int activeCount() const;
    [[nodiscard]] SshLink* promptLink() const;

    Q_INVOKABLE void add(TerminalSession* session);
    Q_INVOKABLE void activate(int index);
    Q_INVOKABLE void activateNext(int step); // Ctrl+Tab
    Q_INVOKABLE void move(int from, int to);
    // Tira a aba sem encerrar a sessão; quem chama decide o resto.
    Q_INVOKABLE void take(TerminalSession* session);
    Q_INVOKABLE [[nodiscard]] TerminalSession* at(int index) const;
    Q_INVOKABLE [[nodiscard]] int indexOf(const TerminalSession* session) const;
    Q_INVOKABLE [[nodiscard]] QVariantList sessions() const;
    // Servidores de produção que receberiam o que for digitado (LST-11).
    Q_INVOKABLE [[nodiscard]] QStringList productionNames() const;

    // Macros (ABA-07).
    Q_INVOKABLE void startRecording();
    Q_INVOKABLE QString stopRecording(); // o texto da macro
    // Repete no terminal atual, ou em todos os que participam.
    Q_INVOKABLE void playMacro(const QString& text);

  signals:
    void countChanged();
    void panesChanged();
    void multiExecChanged();
    void recordingChanged();
    void activeCountChanged();
    void promptLinkChanged();

  private:
    void route(TerminalSession* from, const TerminalInput& input);
    void record(const TerminalSession& session, const TerminalInput& input);
    void deliver(TerminalSession* from, const TerminalInput& input);
    [[nodiscard]] std::vector<TerminalSession*> receivers() const;
    void attach(TerminalSession* session);
    void drop(TerminalSession* session);
    void fillPanes();
    void notifyPanes();
    [[nodiscard]] int paneCount() const { return layout_ == Single ? 1 : layout_ == Grid ? 4 : 2; }

    std::vector<TerminalSession*> sessions_;
    std::vector<TerminalSession*> panes_{nullptr};
    int layout_ = Single;
    int focused_ = 0;
    bool multiExec_ = false;
    bool recording_ = false;
    bool paused_ = false;
    std::vector<zenor::ssh::MacroStep> steps_;
};
