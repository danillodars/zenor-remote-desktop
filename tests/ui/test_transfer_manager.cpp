// Fila de transferências (TransferManager): nenhum arquivo substitui outro
// de mesmo nome que ainda está na fila. Sem servidor e sem janela.
#include "ztest.h"

#include "TransferManager.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

namespace {

QString writeFile(const QString& path, const QByteArray& content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (file.open(QIODevice::WriteOnly))
        file.write(content);
    return path;
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool waitFinished(const TransferManager& manager) {
    QElapsedTimer timer;
    timer.start();
    while (manager.activeCount() > 0 && timer.elapsed() < 10000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    return manager.activeCount() == 0;
}

} // namespace

ZTEST(arquivos_de_mesmo_nome_chegam_os_dois) {
    const QTemporaryDir root;
    const QString a = writeFile(root.filePath("a/x.txt"), "de a");
    const QString b = writeFile(root.filePath("b/x.txt"), "de b");
    const QString c = writeFile(root.filePath("c/x.txt"), "de c");
    TransferManager manager(root.filePath("destino"));
    manager.enqueueFiles({QUrl::fromLocalFile(a), QUrl::fromLocalFile(b)});
    manager.enqueueFiles({QUrl::fromLocalFile(c)}); // solto com a fila ainda andando
    ZCHECK(waitFinished(manager));
    ZCHECK_EQ(readFile(root.filePath("destino/x.txt")), QByteArray("de a"));
    ZCHECK_EQ(readFile(root.filePath("destino/x (1).txt")), QByteArray("de b"));
    ZCHECK_EQ(readFile(root.filePath("destino/x (2).txt")), QByteArray("de c"));
}

ZTEST(pastas_de_mesmo_nome_nao_se_misturam) {
    const QTemporaryDir root;
    writeFile(root.filePath("a/pasta/sub/x.txt"), "de a");
    writeFile(root.filePath("b/pasta/sub/x.txt"), "de b");
    TransferManager manager(root.filePath("destino"));
    manager.enqueueFiles(
        {QUrl::fromLocalFile(root.filePath("a/pasta")), QUrl::fromLocalFile(root.filePath("b/pasta"))});
    ZCHECK(waitFinished(manager));
    ZCHECK_EQ(readFile(root.filePath("destino/pasta/sub/x.txt")), QByteArray("de a"));
    ZCHECK_EQ(readFile(root.filePath("destino/pasta (1)/sub/x.txt")), QByteArray("de b"));
}

ZTEST(nomes_iguais_depois_de_saneados_chegam_os_dois) {
    const QTemporaryDir root;
    writeFile(root.filePath("pasta/a:b.txt"), "dois pontos");
    writeFile(root.filePath("pasta/a_b.txt"), "sublinhado");
    TransferManager manager(root.filePath("destino"));
    manager.enqueueFiles({QUrl::fromLocalFile(root.filePath("pasta"))});
    ZCHECK(waitFinished(manager));
    // A ordem de leitura da pasta não é garantida.
    const QByteArray first = readFile(root.filePath("destino/pasta/a_b.txt"));
    const QByteArray second = readFile(root.filePath("destino/pasta/a_b (1).txt"));
    ZCHECK((first == "dois pontos" && second == "sublinhado") ||
           (first == "sublinhado" && second == "dois pontos"));
}

// Até a 0.4.2 a fila parava: o fim da cópia cancelada chegava depois de o
// item sair da lista e era ignorado, e o worker ficava "ocupado" para sempre.
ZTEST(cancelar_e_limpar_nao_para_a_fila) {
    const QTemporaryDir root;
    const QString a = writeFile(root.filePath("a.txt"), "a");
    const QString b = writeFile(root.filePath("b.txt"), "b");
    TransferManager manager(root.filePath("destino"));
    manager.enqueueFiles({QUrl::fromLocalFile(a), QUrl::fromLocalFile(b)});
    // Sem voltar ao laço de eventos: o aviso de fim ainda não foi tratado.
    manager.cancel(manager.data(manager.index(0), TransferManager::IdRole).toDouble());
    manager.clearFinished();
    ZCHECK_EQ(manager.rowCount(), 1);
    ZCHECK(waitFinished(manager));
    ZCHECK_EQ(readFile(root.filePath("destino/b.txt")), QByteArray("b"));
}

int main(int argc, char** argv) {
    const QCoreApplication app(argc, argv);
    return ztest::runAll();
}
