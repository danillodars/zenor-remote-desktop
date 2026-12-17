#include "ztest.h"

#include "transfer/PathSafety.h"
#include "transfer/TransferQueue.h"

using namespace zenor::transfer;

ZTEST(fila_ciclo_de_vida) {
    TransferQueue q;
    int notified = 0;
    q.setListener([&](const TransferItem&) { ++notified; });

    const auto id1 = q.enqueue(TransferDirection::Download, "C:\\doc.pdf", "/tmp/doc.pdf", 1000);
    const auto id2 = q.enqueue(TransferDirection::Upload, "/tmp/a.txt", "C:\\a.txt", 500);

    // Só um ativo por vez com maxActive=1.
    ZCHECK_EQ(q.nextToActivate(1).value_or(0), id1);
    ZCHECK(!q.nextToActivate(1).has_value());

    ZCHECK(q.updateProgress(id1, 400));
    ZCHECK_EQ(q.find(id1)->doneBytes, 400u);
    ZCHECK(q.markCompleted(id1));
    ZCHECK(q.find(id1)->state == TransferState::Completed);

    ZCHECK_EQ(q.nextToActivate(1).value_or(0), id2);
    ZCHECK(q.markFailed(id2, "conexão perdida"));
    ZCHECK(q.find(id2)->state == TransferState::Failed);

    // Retry volta para a fila com progresso zerado.
    ZCHECK(q.retry(id2));
    ZCHECK(q.find(id2)->state == TransferState::Queued);
    ZCHECK_EQ(q.find(id2)->doneBytes, 0u);
    ZCHECK_EQ(q.nextToActivate(1).value_or(0), id2);
    ZCHECK_EQ(q.find(id2)->attempts, 2u);

    ZCHECK(q.cancel(id2));
    ZCHECK(!q.retry(999)); // id inexistente

    q.clearFinished();
    ZCHECK_EQ(q.items().size(), 0u);
    ZCHECK(notified > 0);
}

ZTEST(fila_pausa_e_retomada) {
    TransferQueue q;
    const auto id = q.enqueue(TransferDirection::Download, "a", "b", 10);
    ZCHECK(q.nextToActivate().has_value());
    ZCHECK(q.pause(id));
    ZCHECK(q.find(id)->state == TransferState::Paused);
    ZCHECK(q.resume(id));
    ZCHECK(q.find(id)->state == TransferState::Queued);
}

ZTEST(sanitizacao_de_nomes_remotos) {
    ZCHECK_EQ(sanitizeRemoteName("relatorio.pdf"), "relatorio.pdf");
    // Pontos iniciais são removidos (sem arquivos ocultos nem truques relativos).
    ZCHECK_EQ(sanitizeRemoteName("..\\..\\windows\\system32\\cmd.exe"), "_.._windows_system32_cmd.exe");
    ZCHECK_EQ(sanitizeRemoteName("a/b/c.txt"), "a_b_c.txt");
    ZCHECK_EQ(sanitizeRemoteName("  ..escondido  "), "escondido");
    ZCHECK_EQ(sanitizeRemoteName(""), "arquivo");
    ZCHECK_EQ(sanitizeRemoteName("CON.txt"), "_CON.txt"); // nome reservado Windows
    ZCHECK_EQ(sanitizeRemoteName("nome com espaço çã.txt"), "nome com espaço çã.txt");
}

ZTEST(confinamento_lexical) {
    ZCHECK(isLexicallyWithin("/home/user/transfer", "/home/user/transfer/doc.pdf"));
    ZCHECK(isLexicallyWithin("/home/user/transfer", "/home/user/transfer/sub/doc.pdf"));
    ZCHECK(!isLexicallyWithin("/home/user/transfer", "/home/user/transfer/../.ssh/id_rsa"));
    ZCHECK(!isLexicallyWithin("/home/user/transfer", "/etc/passwd"));
    ZCHECK(!isLexicallyWithin("/home/user/transfer", "/home/user/transfer")); // o próprio root
}

ZTEST(resolucao_de_conflitos) {
    const auto exists = [](const std::string& name) { return name == "doc.pdf" || name == "doc (1).pdf"; };
    ZCHECK_EQ(nextAvailableName("novo.pdf", exists), "novo.pdf");
    ZCHECK_EQ(nextAvailableName("doc.pdf", exists), "doc (2).pdf");
    const auto existsHidden = [](const std::string& name) { return name == ".bashrc"; };
    ZCHECK_EQ(nextAvailableName(".bashrc", existsHidden), ".bashrc (1)");
}

ZTEST_MAIN()
