# Suporte a arquivos .rdp

O parser aceita UTF-16LE/BE com BOM (como o MSTSC grava), UTF-8 com ou sem
BOM e UTF-16LE sem BOM (por heurística). Linhas malformadas são ignoradas,
com aviso.

## Fidelidade (PRD RDP-04)

Abrir, alterar e salvar um arquivo muda **só as linhas cujo valor mudou**:

- linhas intactas mantêm texto, tipo e posição;
- chaves desconhecidas são mantidas;
- um campo de texto apagado na interface sai do arquivo;
- uma chave ausente só é acrescentada quando o valor difere do padrão que o
  MSTSC assume na ausência dela;
- a porta em `full address` prevalece sobre `server port`, como no MSTSC;
- "Salvar" mantém a codificação original; "Salvar como" grava em UTF-16LE
  com BOM;
- arquivos assinados (`signature`, `signscope`) perdem a assinatura quando
  o conteúdo muda, com aviso.

O `Default.rdp` de um Windows 11 lido e regravado sem mudanças sai
idêntico (teste `test_rdp_fidelity`).

## Padrões

Chave ausente assume o padrão do MSTSC: tela inteira, `keyboardhook` 2,
área de transferência ligada, detecção automática da conexão, gateway não
usado (`gatewayusagemethod` 4), nível de autenticação 2, reconexão
automática. Desvios (PRD, seção 9): impressoras e cartões inteligentes
começam desligados em conexões novas; o valor de um arquivo é respeitado
depois do aviso de confiança.

As opções de experiência ausentes seguem a velocidade da conexão do
arquivo (`connection type`), como as predefinições do MSTSC.

## Chaves interpretadas

| Chave | Mapeamento |
| --- | --- |
| `full address`, `server port` | computador e porta (IPv6 com e sem colchetes) |
| `username`, `domain` | usuário (aceita `DOMÍNIO\usuário`) e domínio; nunca a senha |
| `prompt for credentials`, `administrative session` | sempre pedir credenciais; sessão de administração |
| `screen mode id`, `desktopwidth`, `desktopheight`, `desktop size id`, `session bpp` | tela inteira ou janela, resolução, cores |
| `use multimon`, `selectedmonitors`, `span monitors`, `singlemoninwindowedmode` | monitores |
| `smart sizing`, `dynamic resolution`, `displayconnectionbar`, `pinconnectionbar`, `winposstr` | exibição (`winposstr` é preservada) |
| `audiomode`, `audiocapturemode` | áudio e microfone |
| `keyboardhook` | "Aplicar combinações de teclas do Windows" |
| `redirectclipboard`, `redirectprinters`, `redirectsmartcards`, `redirectcomports`, `redirectwebauthn` | recursos locais |
| `drivestoredirect` | unidades: caminhos separados por `;`, `%` (pasta pessoal), `*` (todas), `DynamicDrives`; letras do Windows são ignoradas com aviso |
| `camerastoredirect`, `usbdevicestoredirect`, `devicestoredirect` | câmeras, USB, MTP/PTP (este sem suporte no FreeRDP; preservado) |
| `connection type`, `disable wallpaper`, `allow font smoothing`, `allow desktop composition`, `disable full window drag`, `disable menu anims`, `disable themes`, `bitmapcachepersistenable`, `compression` | experiência |
| `networkautodetect`, `bandwidthautodetect`, `autoreconnection enabled`, `autoreconnect max retries` | rede e reconexão |
| `enablecredsspsupport`, `authentication level`, `negotiate security layer` | segurança |
| `gatewayhostname`, `gatewayusagemethod`, `gatewaycredentialssource`, `gatewayprofileusagemethod`, `promptcredentialonce` | RD Gateway |
| `loadbalanceinfo` | farms RDS |
| `alternate shell`, `shell working directory`, `remoteapplication*` | programas e RemoteApp |

## Extensões Zenor

Prefixo `zenor `, preservado por outros clientes como chave desconhecida:

| Chave | Significado |
| --- | --- |
| `zenor name`, `zenor group` | nome e grupo do favorito |
| `zenor transfer drive` | arrastar arquivos para a sessão |
| `zenor allow rdp security` | permite a segurança RDP sem TLS |

Chaves de versões anteriores, aceitas na leitura e retiradas do arquivo na
regravação:

- `zenor capture mode` (versão 0.1): convertida para `keyboardhook`
  (0 → 1, 1 → 2, 2 → 0).
- `zenor reviewed` (até a 0.2.1): ignorada. Marcava, dentro do próprio
  arquivo, que o aviso de confiança já tinha sido respondido, e qualquer
  arquivo podia trazê-la.

## Aviso de confiança (PRD SEG-06)

Antes de conectar com as opções de um arquivo `.rdp`, o Zenor mostra o
aviso com os recursos que o arquivo pede. Nada escrito dentro do arquivo
dispensa o aviso. Ele só deixa de aparecer em dois casos, registrados fora
do arquivo, em `~/.config/zenor-remote-desktop/trusted_rdp`:

- **Arquivo próprio.** Gravado por este usuário no Zenor ("Salvar", "Salvar
  como" ou favoritos) com as opções já revisadas, isto é, escolhidas na
  janela ou aceitas no aviso. O Zenor guarda o SHA-256 do conteúdo: copiar
  ou renomear o arquivo não muda nada, e qualquer alteração feita fora do
  Zenor volta a pedir o aviso. Para outro usuário, ou em outro computador,
  o mesmo arquivo é de origem desconhecida.
- **"Não perguntar novamente sobre conexões com este computador".** Vale
  para o computador (nome e porta), o conjunto de recursos, as unidades e o
  gateway aceitos; um arquivo que peça mais, outra pasta ou outro gateway
  volta a perguntar. Aprovações gravadas até a 0.4.1 não registravam as
  unidades nem o gateway: arquivos que os usam perguntam mais uma vez.

Salvar um arquivo de origem desconhecida sem responder ao aviso não o torna
próprio, e no modo `/public` nada é registrado. O `Default.rdp` da pasta de
configuração (as opções da última conexão) não passa pelo aviso: só o Zenor
o grava.

Arquivos e favoritos gravados por versões até a 0.2.1 não estão
registrados: mostram o aviso até que se marque "Não perguntar novamente" ou
até serem salvos de novo depois de aceito o aviso.

## Ignoradas de propósito

`password 51:b` (senha cifrada pelo Windows): inútil fora do Windows; a
senha fica no cofre do sistema.
