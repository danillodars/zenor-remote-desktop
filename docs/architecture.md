# Arquitetura

Princípio: separar a lógica de protocolo dos detalhes do compositor e da
interface. O repositório tem estas camadas:

```
┌──────────────────────────────────────────────────────────────────┐
│ apps/desktop: zenor-remote-desktop + zenorui (Qt 6 / QML)        │
│  Main, HomePage, ConnectionEditor, SessionWindow, diálogos        │
│  AppController, Appearance, ConnectionOptions, ProfilesModel,     │
│  SessionViewModel, SessionItem, RemoteMimeData, TransferManager,  │
│  DesktopEnvironment, DiagnosticsSupport, ConnectionListModel,     │
│  CredentialVault (cofre de senhas, numa thread própria)           │
├──────────────────────────────────────────────────────────────────┤
│ zenorrdp (C++20 + FreeRDP 3, sem Qt)                              │
│  FreeRdpSession (IRdpSession), SettingsMapper, CliprdrBridge,     │
│  ErrorMapping, FreeRdpLog                                         │
├──────────────────────────────────────────────────────────────────┤
│ zenorssh (C++20 + libssh, sem Qt)                                 │
│  SshConnection, NetConnect, SshKeys, X11Auth                      │
│ zenorterminal (C++20 + libvterm, sem Qt)                          │
│  Terminal, SequenceFilter, TerminalText                           │
├──────────────────────────────────────────────────────────────────┤
│ zenorplatform (X11): captura de teclado, locks, layout XKB        │
├──────────────────────────────────────────────────────────────────┤
│ zenorcore (C++20 puro, sem Qt e sem FreeRDP)                      │
│  ConnectionProfile, RdpFile(+Mapper), ProfileStore, CommandLine,  │
│  RecentConnections, RdpTrust, UserName, Diagnostics, Paths,       │
│  DiagnosticLog, FreeRdpCompat,                                    │
│  KeyboardMapper, KeyboardTranslator, PointerEncoding,             │
│  KeyboardLayouts, MonitorLayout, DisplayGeometry,                 │
│  DriveRedirection, TransferQueue, PathSafety,                     │
│  CertificatePolicy, SecretToolStore                               │
└──────────────────────────────────────────────────────────────────┘
```

O núcleo é testado sem Qt e sem servidor (`tests/unit`). O adaptador é
testado contra um servidor RDP feito com libfreerdp-server3
(`tests/integration`). A interface é uma biblioteca estática com o módulo
QML, usada pelo aplicativo e pelos testes de interface (`tests/ui`).

O módulo QML `Zenor` tem todos os arquivos numa pasta só
(`apps/desktop/qml/`), cada um na raiz do módulo no qrc
(`QT_RESOURCE_ALIAS`): com subpastas, o módulo carregado só do qrc perdia o
singleton `Theme`. `Theme.qml` concentra cores, espaços e fontes dos temas
claro e escuro (o teste `theme_tokens` impede valores fixos fora dele);
os componentes `Z*` (botões, campos, diálogos, cartões, ícones de
`Icons.js`) montam as telas. `Appearance` lê o tema do sistema pelo portal
XDG (D-Bus); `ConnectionListModel` alimenta a lista da tela inicial
(favoritas, grupos, recentes, filtro).

## Peças principais

- `RdpFileMapper`: tabela de chaves `.rdp` (nome, padrão que o MSTSC
  assume na ausência da chave, se o MSTSC sempre a grava). Na regravação,
  só muda as linhas cujo valor mudou.
- `ConnectionOptions`: as opções em edição, expostas ao QML como
  propriedades. Guarda o perfil completo e o documento `.rdp` de origem,
  para que salvar não perca chaves sem controle na interface.
- `KeyboardTranslator`: atalhos do MSTSC, estado das teclas no remoto,
  repetição automática e Pause/Break. É compartilhado pelas janelas de uma
  sessão (uma por monitor), para que nada fique preso.
- `RdpTrust`: o aviso de arquivos `.rdp` de origem desconhecida e o que o
  dispensa, sempre guardado fora do arquivo: as aprovações "Não perguntar
  novamente" (por computador) e a impressão digital (SHA-256 do conteúdo)
  dos arquivos que o próprio usuário gravou pelo Zenor. Nada escrito
  dentro de um `.rdp` dispensa o aviso.
- `DriveRedirection`: decide o que vai ao FreeRDP pelo caminho real (raiz
  recusada, pasta pessoal e "todas as unidades" com confirmação).
- `CliprdrBridge`: a área de transferência remota é anunciada à GUI como
  lista de formatos; os dados são pedidos ao servidor quando um aplicativo
  local cola (`RemoteMimeData`).
- `SettingsMapper` (`applySessionSettings`): perfil + ambiente + versão do
  FreeRDP carregado → `rdpSettings`. Função sem servidor, testada em
  `test_settings_mapper`; devolve o que decidiu além do perfil (cache
  persistente, contornos aplicados).
- `FreeRdpCompat`: a tabela única de contornos de defeitos do FreeRDP
  (versões afetadas, recurso desligado, motivo) e a faixa de versões
  testada. Decide pela versão carregada (`freerdp_get_version`), porque o
  sistema atualiza o FreeRDP sem recompilar o Zenor.
- `DiagnosticLog` e `FreeRdpLog`: o log de diagnóstico (desligado por
  padrão; `~/.cache/zenor-remote-desktop/logs/`, rotação, segredos
  removidos, número da tentativa em cada linha). O WLog do FreeRDP vai
  sempre por um callback do Zenor, instalado antes de qualquer sessão
  (trocar o destino do WLog com sessões abertas não é seguro; trocar o
  nível é): desligado, o callback faz o que o FreeRDP faria (saída de erro
  no nível de `WLOG_LEVEL`); ligado, grava em depuração no arquivo.

## Interfaces internas

- `IRdpSession` (`src/rdp/IRdpSession.h`): contrato do adaptador de
  protocolo. Entrada (teclas, Pause, Unicode, mouse, roda, sincronização de
  locks), área de transferência (anunciar e buscar sob demanda), layout de
  monitores, unidade em tempo de execução. Callbacks de quadro, estado,
  certificado, credenciais, cursor, qualidade da rede e estado dos canais.
- `ICredentialStore` (`src/security/ICredentialStore.h`): uma credencial
  por computador; implementação via `secret-tool`.

## Modelo de threads

- **Thread da GUI:** Qt/QML, view-models, área de transferência local.
- **Thread da sessão** (uma por conexão, criada por `FreeRdpSession`):
  `freerdp_connect`, loop `WaitForMultipleObjects` +
  `freerdp_check_event_handles`, drenagem da fila de entrada e os
  callbacks do núcleo do FreeRDP (quadros, cursor, certificado,
  credenciais, eventos de canal).
- **Threads dos canais** (criadas pelo FreeRDP): o `cliprdr` processa as
  mensagens do servidor numa thread própria, onde rodam os callbacks do
  `CliprdrBridge`; os canais dinâmicos (gráfico, resolução) rodam na
  thread do `drdynvc`. O estado do `CliprdrBridge` fica sob um mutex, e os
  callbacks encontram a ponte por um registro próprio: `context->custom`
  pertence à camada de arquivos do FreeRDP.

| Direção | Mecanismo |
| --- | --- |
| GUI → sessão (teclas, mouse, área de transferência, layout, unidade) | fila com mutex + evento winpr que acorda o loop; movimentos seguidos viram um só |
| Sessão → GUI (quadros) | cópia das regiões sujas para `QImage` sob mutex; região acumulada; um aviso pendente por vez |
| Sessão → GUI (estado, cursor, rede, canais) | `QMetaObject::invokeMethod` em fila |
| Sessão → GUI (certificado, credenciais) | pedido em fila para a thread da GUI, guardado até a janela da sessão avisar que está montada (`windowReady`), e só então o sinal; a sessão espera numa `QWaitCondition`; o QML responde por `resolveCertificate`/`resolveCredentials`; `stop()` acorda e cancela |
| GUI → sessão → GUI (colar do remoto) | promessa na fila da sessão; a GUI espera com tempo limite |

## SSH

- **`SshConnection`** (uma thread por conexão) é a única a usar a libssh:
  a sessão, os canais (terminal, comandos, SFTP, túneis) e os túneis
  avançam num laço só, sem bloquear. A interface manda tarefas com `post()`;
  as perguntas (identidade, senha) param a thread até a resposta. Um
  servidor de salto é outra `SshConnection`, cujo canal vira o transporte.
- Ler um canal faz a libssh receber pacotes de todos. Por isso o laço
  compara o contador de pacotes antes de dormir: sem isso, dados já
  recebidos esperavam até 1 s.
- **`Terminal`** usa da libvterm só o interpretador. A tela e o histórico
  são próprios: os dela copiam tudo a cada linha e têm falhas de memória ao
  redimensionar. `SequenceFilter` deixa passar só sequências completas e
  dentro dos limites.
- **`FileTransferEngine`** grava num nome temporário e renomeia no fim; a
  retomada confere tamanho e data e refaz a última janela.
- Na camada Qt, `SshLink` leva uma conexão à interface; `TerminalSession`
  junta conexão, terminal, gravação e arquivos de uma aba; `TerminalItem`
  desenha; `TunnelManager` e `GroupRunner` têm conexões próprias.
- **RDP por um servidor SSH:** o `SessionViewModel` abre um proxy SOCKS5 em
  `127.0.0.1`, com senha sorteada, e o FreeRDP conecta ao computador final
  por ele. Certificado e histórico continuam sendo os do computador final.
- As telas de SSH são criadas no primeiro uso (`SshTools.qml`), para não
  atrasar a abertura de quem usa só o RDP.

## Quadros

O GDI do FreeRDP fica em `PIXEL_FORMAT_BGRX32`, que corresponde a
`QImage::Format_RGB32` em little-endian: a cópia de cada região é um
`memcpy` por linha. O pipeline gráfico (RDPGFX) fica ligado com 32 bits
por pixel. `SessionItem` chama `update(rect)` só nas regiões alteradas; o
`QQuickPaintedItem` repinta e envia à GPU só essas regiões.

## Reconexão

Uma sessão só conta como estabelecida com o primeiro quadro, depois do
retorno de `freerdp_connect` (PRD de robustez, ROB-01). Uma queda antes
disso, depois do logon e sem motivo do servidor, é
`dropped-after-logon`: na primeira conexão termina em erro, sem reconexão.

Quando a rede cai no meio de uma sessão estabelecida (sem motivo
informado pelo servidor), o `SessionViewModel` faz até 20 novas conexões
com espera crescente (1 a 5 s), usando as credenciais da memória da
janela e aceitando de novo o certificado já aceito nela. A última imagem
fica na tela, escurecida, com a causa da última falha. Duas tentativas
seguidas que caem antes do primeiro quadro encerram a reconexão; o erro
final traz a causa da última falha.

## Certificados

O FreeRDP recebe sempre o nível de autenticação 2 (nunca 0, que aceitaria
qualquer certificado em silêncio). A semântica do MSTSC (0 conectar sem
avisar, 1 não conectar, 2 avisar) é aplicada no callback, onde um
certificado trocado sempre alerta. O FreeRDP guarda os certificados
fixados em `~/.config/zenor-remote-desktop/freerdp`; o Zenor mantém também
`known_hosts`.

## Arquivos de configuração

Em `~/.config/zenor-remote-desktop/`:

| Arquivo | Conteúdo |
| --- | --- |
| `Default.rdp` | Opções da última conexão (como o `Default.rdp` oculto do MSTSC) |
| `connections/*.rdp` | Favoritos: arquivos `.rdp` comuns, com chaves `zenor *` |
| `recent` | Últimos 10 computadores e usuários |
| `trusted_rdp` | O que dispensa o aviso de arquivos `.rdp`: aprovações por computador e impressões digitais dos arquivos gravados pelo usuário |
| `known_hosts` | Certificados fixados |
| `ssh/*.conf` | Conexões SSH, uma por arquivo (texto `chave=valor`; chaves desconhecidas são preservadas; sem senhas) |
| `tunnels.conf`, `commands.conf`, `macros.conf` | Túneis, comandos salvos e macros |
| `freerdp/` | Configuração do FreeRDP (certificados que ele fixa) |

O cache persistente de bitmaps fica em
`~/.cache/zenor-remote-desktop/bitmapcache/` (pasta 0700, arquivo 0600; é
validado e, se preciso, recriado no formato v3 antes de cada conexão,
porque o canal gráfico do FreeRDP falha com um arquivo ausente ou v2;
desligado com o FreeRDP 3.33.1 ou mais novo, cuja lista de chaves do cache
o Windows recusa; ver `src/core/FreeRdpCompat.cpp`), o log de diagnóstico,
quando ligado, em `~/.cache/zenor-remote-desktop/logs/` (pasta 0700,
arquivos 0600) e
as pastas de transferência em `~/.local/share/Zenor/Zenor Remote
Desktop/transfer/<computador>`.
