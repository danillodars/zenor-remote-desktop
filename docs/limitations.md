# Limitações conhecidas

Princípio do plano: não prometer o que o ambiente não permite; mostrar a
limitação em vez de fingir que funcionou.

## Validação

A versão 0.2.1 corrige os defeitos da primeira conexão a um Windows real
(o programa fechava ao ativar a área de transferência; a conexão caía
depois do logon por causa do cache persistente de bitmaps), e o pacote
0.2.2-2 corrige a conexão que ficava em "Conectando..." porque o aviso de
certificado não aparecia (servidor na rede local), e o pacote 0.2.2-3, a
conexão que caía logo depois do logon com o FreeRDP 3.33.1 ou mais novo
(ver "Tela"). Com a
0.4.3, três casos do roteiro de `tests/manual/checklist.md` passaram num
Windows 11: colar um texto copiado antes de conectar, soltar dois arquivos
de mesmo nome e conectar com o chaveiro bloqueado. O resto do roteiro não
foi executado, e nada foi validado num Windows Server. Os testes automáticos
usam um servidor RDP feito com a biblioteca de servidor do FreeRDP, que
cobre conexão, certificado, teclado, mouse, cursor, quadros, a área de
transferência (texto nos dois sentidos) e os motivos de desconexão, mas
não o comportamento específico do Windows (GPO, RDS, gateway, impressoras,
áudio, cartões inteligentes) nem o canal gráfico (RDPGFX).

A interface nova da versão 0.4.0 (PRD do redesenho) não passou pelo teste
com usuários nem pelo leitor de tela Orca.

O comportamento de minimizar, maximizar e tela inteira da 0.4.1 foi
provado no GNOME/Zorin X11 com um monitor e testado contra o servidor de
teste; KDE, Wayland, dois monitores e um Windows real ficam no roteiro
manual.

A versão 0.3.0 (PRD de robustez) também não foi validada num Windows: a
queda logo depois do logon, a reconexão e o log de diagnóstico foram
testados contra o servidor de teste.

O log do FreeRDP imprime "REMOTE HOST IDENTIFICATION HAS CHANGED" também
no primeiro contato com um computador (é o texto da função de aviso de
certificado novo no FreeRDP 3); o aviso que o Zenor mostra distingue
primeiro contato de certificado trocado.

## Teclado

| Ambiente | Comportamento |
| --- | --- |
| X11 | A captura dos atalhos do sistema (Alt+Tab, tecla Windows) segue a opção "Aplicar combinações de teclas do Windows". Ctrl+Alt+Del físico pode chegar ao remoto com a captura ativa, mas o caminho garantido é Ctrl+Alt+End. |
| Wayland | O compositor reserva Alt+Tab, a tecla Windows e outros atalhos. O Zenor ainda não pede a inibição de atalhos ao compositor (protocolo `keyboard-shortcuts-inhibit`): isso exige cabeçalhos do Wayland e APIs privadas do Qt 6.4. A barra de conexão e a ajuda avisam. Os atalhos alternativos do MSTSC (Alt+Page Up, Alt+Home...) funcionam sempre. |
| Métodos de entrada (IME) | O teclado envia teclas físicas, e o layout é o do Windows. Texto composto por um IME local não é enviado; use o IME do Windows. |

Ctrl+Alt+−/+ (capturas de tela) usam as teclas do teclado numérico.

## Tela

- Cache persistente de bitmaps: com o FreeRDP 3.33.1 ou mais novo, fica
  desligado, mesmo com a opção marcada; o painel "Recursos desta sessão"
  mostra isso. Essas versões enviam a lista de chaves do cache com totais
  que o Windows recusa, e a conexão cai logo depois do logon assim que o
  cache tem entradas. Sem ele, reconectar redesenha a tela do zero, como
  na primeira conexão. A regra fica em `src/core/FreeRdpCompat.cpp`, e o
  defeito ainda não foi reportado ao FreeRDP (rascunho em
  [upstream/freerdp-persistent-key-list.md](upstream/freerdp-persistent-key-list.md)).
- Múltiplos monitores: uma janela de tela inteira por monitor. Não foi
  testado com vários monitores físicos.
- H.264 (AVC420/444) só quando o FreeRDP instalado tem suporte. O FreeRDP
  do Ubuntu 24.04 vem sem H.264; o pipeline gráfico usa RemoteFX e
  progressive.
- A posição da janela salva no arquivo (`winposstr`) é preservada, mas
  ainda não aplicada. O modo da janela também não é lembrado de uma
  conexão para outra (JAN-18, P2).
- Minimizar e restaurar (PRD janela e tela inteira): provado no GNOME/Zorin
  X11 (Mutter), que devolve a tela inteira e a janela maximizada. Em
  outros gerenciadores, se a janela voltar comum, o Zenor pede o modo de
  novo. No Wayland o sistema não informa que a janela foi minimizada: com
  vários monitores, as janelas dos monitores extras só somem quando a
  sessão é minimizada pelo botão da barra do Zenor, e voltam quando a
  sessão é ativada; elas continuam na barra de tarefas do Wayland (o
  pedido para tirá-las é do X11). KDE e Wayland não foram testados.
- Com a sessão minimizada, o Windows continua mandando imagens (o pedido
  para parar, Suppress Output, é o JAN-17, P2).

## RemoteApp

Janelas integradas de RemoteApp (RAIL) não existem ainda. Um arquivo que
abre um programa publicado com alias (`||app`) mostra um aviso e oferece
abrir a área de trabalho completa. Programas comuns (caminho do
executável) abrem dentro da janela da sessão.

## Área de transferência e arquivos

- Texto, HTML, RTF e imagens nos dois sentidos, buscados só ao colar.
- Arquivos: copiar no Linux e colar no Explorador usa a camada de arquivos
  do FreeRDP; copiar no Windows e colar no Linux precisa de FUSE (`fuse3`):
  os arquivos aparecem numa pasta virtual e são lidos do Windows ao colar.
  Até a 0.4.0-1 só o texto passava com um Windows real (ver o changelog
  do pacote); a 0.4.0-2 foi testada contra o servidor de teste, que imita
  as regras do Windows, e contra um Windows real só com texto.
- Arrastar e soltar para a sessão usa a pasta de transferência
  (`\\tsclient\Zenor`), compartilhada só depois do consentimento. Drop
  nativo dentro de um aplicativo do Windows não existe (o MSTSC também não
  tem).
- Políticas do servidor que bloqueiam a área de transferência ou unidades
  são respeitadas; o painel "Recursos desta sessão" mostra o que o servidor
  liberou.

## Dispositivos

- Para unidades, impressoras e cartões inteligentes, o FreeRDP não informa
  se o servidor recusou um dispositivo específico: o painel mostra
  "solicitado".
- Câmeras, USB e WebAuthn dependem de canais opcionais do FreeRDP. O
  FreeRDP do Ubuntu 24.04 vem sem WebAuthn; recursos sem canal aparecem
  como indisponíveis.
- Letras de unidade do Windows em `drivestoredirect` (`C:\`) não existem no
  Linux e são ignoradas, com aviso.
- `devicestoredirect` (câmeras e celulares MTP/PTP) não tem suporte no
  FreeRDP; a chave é preservada no arquivo.

## Arquivos .rdp

- Arquivos assinados: a assinatura é removida quando o conteúdo muda, com
  aviso. O Zenor não verifica assinaturas.
- `password 51:b` (senha cifrada pelo Windows) é ignorado.
- Aberto por um arquivo `.rdp` ou por `/v:`, o Zenor mostra a janela
  inicial por trás do aviso de confiança e do pedido de credenciais, porque
  os diálogos vivem nela; o MSTSC mostra só os diálogos.
- Arquivos e favoritos gravados por versões até a 0.2.1 mostram o aviso de
  confiança até serem salvos de novo depois de aceito, ou até a caixa "Não
  perguntar novamente" ser marcada (ver
  [rdp-file-support.md](rdp-file-support.md)).

## Conexão e diagnóstico

- A sessão só conta como estabelecida com o primeiro quadro do servidor.
  Não há tempo limite para esse quadro: um servidor com logon muito lento
  (GPO, perfil móvel) fica em "Conectando..." até mostrar a área de
  trabalho, e só uma queda real conta como falha.
- O log de diagnóstico remove as senhas e PINs digitados na janela da
  sessão. Senhas que o FreeRDP lê por outro caminho (um `.rdp` com senha
  em texto, que o Zenor não aceita) não são conhecidas pelo log.
- O custo de CPU do log em nível de depuração ainda não foi medido
  (NFR-09).

## SSH

- **Validação:** testado contra o OpenSSH neste computador, não com
  servidores de produção, Windows com OpenSSH Server ou equipamentos de
  rede antigos.
- **Chaves de segurança física (FIDO2):** a libssh 0.10 não assina com
  elas. Kerberos, Mosh e SCP não existem.
- **Sessão que sobrevive à queda:** precisa do `tmux` no servidor. Dentro
  dele, parte do histórico fica no servidor.
- **Aviso de comando terminado e "seguir a pasta":** dependem de o shell
  informar (bash, zsh e fish); o Zenor pergunta antes de ativar.
- **Importação do MobaXterm:** o formato não é documentado. A prévia mostra
  o que entra; senhas nunca são importadas.
- **Túneis com um clique e monitor:** só com Linux no servidor.
- **Proxy com usuário e senha** não tem suporte.
- **Conexão do Windows por um servidor SSH:** o Zenor grava a escolha no
  `.rdp` numa chave própria. Num arquivo vindo de fora ela é ignorada, para
  que ninguém escolha por qual servidor a sua conexão passa.
- **X11:** vai para o servidor X em uso (X11 ou Xwayland) e precisa do
  `xauth` nos dois lados.

## Distribuições

Requer FreeRDP 3 (Ubuntu 24.04+, Debian 13+ ou derivados). Testado de
3.32.0 a 3.33.1; com outra versão a ajuda avisa. O pacote não impede
versões mais novas do FreeRDP, para não segurar as atualizações de
segurança do sistema.

## Cofre de credenciais

Usa o `secret-tool` (Secret Service: gnome-keyring, KWallet). Sem cofre, a
opção "Lembrar-me" fica desabilitada e as credenciais são pedidas a cada
conexão. Com o chaveiro bloqueado, a interface continua respondendo e avisa
que espera o cofre; sem resposta em 2 minutos, a senha é pedida. Ao fechar o
programa, uma senha ainda sendo gravada tem 3 segundos para terminar.

## Interface

- **Caps Lock no Wayland:** o Qt não informa o estado da tecla no Wayland.
  O aviso "Caps Lock está ativado" no pedido de senha é deduzido das
  letras digitadas (maiúscula sem Shift), e só aparece depois da primeira
  letra. No X11 o estado é lido do servidor gráfico.
- **Tema do sistema:** lido do portal XDG (`org.freedesktop.portal.Settings`,
  chave `color-scheme`). Sem o portal (ambientes mínimos), o tema é o
  claro; a escolha manual em Preferências continua valendo.
- **Menos animação:** a preferência do sistema por menos animação ainda não
  é seguida (ACE-04); as animações duram no máximo 200 ms.
