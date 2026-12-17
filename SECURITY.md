# Política de Segurança

## Princípios

1. Certificados são sempre validados; a verificação TLS nunca é
   desabilitada por padrão. Troca de certificado gera alerta destacado e
   exige decisão explícita.
2. Credenciais persistem apenas no cofre do sistema (Secret Service),
   com autorização do usuário. Nunca em texto claro, nunca em argumentos
   de linha de comando, nunca em variáveis de ambiente de subprocessos.
3. Logs não contêm senhas, conteúdo de área de transferência, teclas
   digitadas nem conteúdo de arquivos. O teste do cofre confere que a
   senha nunca aparece nos argumentos do `secret-tool`. Também nunca têm
   o texto do terminal nem nomes de arquivos do servidor. Gravar a saída
   do terminal em arquivo é outra coisa: só começa por ação do usuário
   (ou pela opção "sempre" que ele ligou), com um indicador visível na
   aba, em arquivos 0600. O texto gravado pode conter segredos mostrados
   pelo servidor.
4. Compartilhamentos (pastas, microfone, impressoras, dispositivos) são
   opt-in por conexão. Compartilhar `/` é recusado sempre.
5. Políticas do servidor (GPO) que bloqueiam clipboard/dispositivos são
   respeitadas e comunicadas ao usuário — nunca contornadas.
6. Transferências rejeitam path traversal, nomes perigosos, links
   simbólicos e escrita fora da pasta autorizada (`src/transfer/PathSafety`).
7. Arquivos `.rdp` de origem desconhecida passam por um aviso que lista os
   recursos pedidos e destaca pedidos para reduzir a segurança (nível de
   autenticação 0, segurança RDP sem TLS). Nada escrito dentro do arquivo
   dispensa o aviso: o que já foi aprovado ou gravado pelo próprio usuário
   fica registrado fora dele, na configuração do Zenor. Unidades são
   decididas pelo caminho real: a raiz nunca é compartilhada.
8. A segurança RDP antiga (sem TLS) fica desligada por padrão.
9. SSH: a identidade do servidor é conferida antes de enviar qualquer
   senha. Identidade trocada pede uma decisão explícita, e uma chave
   revogada nunca é aceita. Execuções em grupo e túneis automáticos nunca
   aceitam identidades novas.
10. O terminal trata o que vem do servidor como não confiável: pedidos
   para ler a área de transferência são recusados, escrever nela é
   opcional e vem desligado, respostas não devolvem texto escolhido pelo
   servidor, e o interpretador passa por fuzzing com sanitizers.
11. Links `ssh://` pedem confirmação e não podem trazer senha, comando,
   túnel nem encaminhamento. `ProxyCommand` e `Match exec` do
   `~/.ssh/config` só rodam depois de confirmação.
12. Túneis escutam em `127.0.0.1`; abrir para a rede, encaminhar o agente
   e o X11 ficam desligados por padrão, com o risco explicado.

## Reporte de vulnerabilidades

Envie relatórios em privado pelo GitHub, em
[Security > Report a vulnerability](https://github.com/danillodars/zenor-remote-desktop/security/advisories/new).
Não abra issues públicas para vulnerabilidades exploráveis. Prazo-alvo de
primeira resposta: 7 dias.

## Atualização de dependências

FreeRDP, libssh, libvterm e Qt são consumidos dos repositórios da distribuição; correções
de segurança chegam via atualização normal do sistema. O CI compila
contra Ubuntu LTS e Debian testing para detectar quebras cedo. SBOM e
auditoria formal de licenças/dependências estão planejadas para o marco
M4.
