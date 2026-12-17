<p align="center">
  <img src="data/icons/zenor-remote-desktop.svg" width="96" alt="Ícone do Zenor Remote Desktop">
</p>

<h1 align="center">Zenor Remote Desktop</h1>

<p align="center">
  Área de Trabalho Remota do Windows (RDP) e terminais SSH num só aplicativo,<br>
  nativo para Debian, Ubuntu e derivados.
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/licen%C3%A7a-Apache--2.0-1565c0" alt="Licença Apache-2.0"></a>
  <img src="https://img.shields.io/badge/vers%C3%A3o-0.5.0-1565c0" alt="Versão 0.5.0">
  <img src="https://img.shields.io/badge/C%2B%2B-20-1565c0" alt="C++20">
  <img src="https://img.shields.io/badge/Qt-6-1565c0" alt="Qt 6">
  <img src="https://img.shields.io/badge/FreeRDP-3-1565c0" alt="FreeRDP 3">
</p>

<p align="center">
  <a href="#telas">Telas</a> ·
  <a href="#recursos">Recursos</a> ·
  <a href="#instalar">Instalar</a> ·
  <a href="#compilar">Compilar</a> ·
  <a href="#arquitetura">Arquitetura</a> ·
  <a href="#segurança">Segurança</a>
</p>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/imagens/inicio-escuro.png">
    <img src="docs/imagens/inicio-claro.png" width="820" alt="Tela inicial com conexões RDP e SSH na mesma lista, separadas por grupo">
  </picture>
</p>

O Zenor conecta a computadores Windows com os mesmos atalhos, os mesmos
arquivos `.rdp` e a mesma linha de comando da Conexão de Área de Trabalho
Remota (`mstsc`). Na mesma lista ficam os servidores SSH, com terminal em
abas, arquivos, túneis e chaves. A interface usa linguagem simples, em
português e inglês, com tema claro e escuro.

> [!NOTE]
> **Projeto em desenvolvimento.** O RDP ainda foi pouco validado contra
> Windows reais: só três casos do
> [roteiro manual](tests/manual/checklist.md#execuções-registradas) foram
> executados, num Windows 11. Os testes automáticos usam um servidor RDP de
> teste feito com o FreeRDP e, no SSH, o `sshd` do OpenSSH.

## Telas

As capturas usam servidores e usuários fictícios.

### Terminal SSH com os arquivos do servidor ao lado

![Terminal SSH com o painel de arquivos do servidor e uma transferência concluída](docs/imagens/terminal-arquivos.png)

### Digitar em vários terminais ao mesmo tempo

![Dois terminais divididos no tema escuro, recebendo a mesma digitação](docs/imagens/varios-terminais.png)

<table>
  <tr>
    <td width="50%"><img src="docs/imagens/editor-recursos.png" alt="Editor de conexão RDP na seção Recursos"><br><b>Editor da conexão:</b> som, teclado, área de transferência e impressoras</td>
    <td width="50%"><img src="docs/imagens/aviso-arquivo-rdp.png" alt="Aviso de confiança ao abrir um arquivo .rdp desconhecido"><br><b>Arquivo <code>.rdp</code> desconhecido:</b> mostra o que ele pede antes de conectar</td>
  </tr>
  <tr>
    <td><img src="docs/imagens/tuneis.png" alt="Painel de túneis e portas abertas no servidor"><br><b>Túneis:</b> portas do servidor abertas com um clique</td>
    <td><img src="docs/imagens/grupo.png" alt="Resultado de um comando executado em quatro servidores"><br><b>Executar em um grupo:</b> um comando, vários servidores</td>
  </tr>
</table>

## Recursos

### Área de Trabalho Remota (RDP)

- NLA/CredSSP e TLS, com aviso de certificado no estilo do MSTSC e fixação
  de certificados; segurança RDP sem TLS desligada por padrão.
- Arquivos `.rdp` regravados sem perder nada: só as linhas alteradas mudam;
  chaves desconhecidas, a codificação e a ordem são preservadas.
- Teclado por scancode (o layout é o do Windows), sincronização de Caps/Num
  Lock e nenhuma tecla ou botão preso.
- Cursor remoto, roda vertical e horizontal, cinco botões.
- Janela 1:1 com barras de rolagem, smart sizing, resolução dinâmica,
  múltiplos monitores (uma janela por monitor) e escala de HiDPI.
- Área de transferência sob demanda: texto, HTML, RTF, imagens e arquivos.
- Unidades (pasta pessoal, volumes, pastas avulsas), impressoras, áudio,
  microfone, cartões inteligentes, portas seriais, RD Gateway e farms RDS.
- Arrastar arquivos para a sessão pela pasta de transferência, com
  consentimento.
- Interface em pt-BR e en-US, tema claro e escuro (segue o sistema),
  operável pelo teclado; mensagens de erro que dizem o que fazer.

### SSH

- Senha, perguntas do servidor (código de uso único), chaves do OpenSSH e
  agente do sistema; identidade conferida com o `~/.ssh/known_hosts`.
- Terminal `xterm-256color` em abas, dividido em até quatro, com busca,
  esquemas de cores, gravação da saída e aviso de comando terminado.
- Arquivos do servidor ao lado do terminal: enviar, baixar, editar e
  continuar transferências interrompidas.
- Túneis locais, remotos e SOCKS5; lista das portas do servidor; X11.
- Servidor de salto, proxy, apelidos do `~/.ssh/config` e sessões que
  sobrevivem à queda (`tmux` no servidor).
- Digitar em vários terminais, executar em um grupo, comandos salvos e
  macros, com a marca "Produção" para os servidores que pedem cuidado.
- Importação do MobaXterm, do PuTTY e do `~/.ssh/config`, sem senhas.

## Para quem vem do Windows

| No MSTSC | No Zenor |
| --- | --- |
| Computador, Nome de usuário, Conectar | Campo único na tela inicial, que conecta ao endereço digitado ou filtra as conexões salvas |
| Abas Geral, Exibição, Recursos Locais, Experiência, Avançado | Editor da conexão em seis seções (Básico, Tela, Recursos, Desempenho, Segurança e rede, Avançado), com os mesmos padrões; o nome de cada opção no Windows aparece na dica e na busca de opções |
| Dois cliques num `.rdp` | Conecta (com o aviso de confiança para arquivos de origem desconhecida) |
| `mstsc /v:srv /f /admin /multimon /edit arq.rdp /l /?` | `zenor-remote-desktop` com as mesmas opções |
| Ctrl+Alt+End, Ctrl+Alt+Break, Ctrl+Alt+Home, Alt+Page Up/Down, Alt+Insert, Alt+Home, Alt+Delete, Ctrl+Alt+−/+ | Iguais |
| "Aplicar combinações de teclas do Windows" | Igual (no Wayland, o sistema mantém Alt+Tab e a tecla Windows) |
| Tela inteira com barra de conexão, reconexão "Tentativa X de 20" | Iguais |
| Credenciais "Segurança do Windows" com "Lembrar-me" | "Entrar em *computador*" com "Lembrar neste computador"; a senha vai para o cofre do sistema só depois do logon |

## Instalar

Com o pacote `.deb` em mãos (para gerá-lo a partir do código, use
`scripts/build-deb.sh`, que grava em `dist/`):

```bash
sudo apt install ./zenor-remote-desktop_0.5.0-1_amd64.deb
```

Dois cliques no arquivo também servem. O `apt` baixa e instala tudo o que
falta, então é preciso internet na instalação. O `dpkg -i` não instala
dependências; se já o usou, complete com `sudo apt install -f`.

## Compilar

```bash
git clone https://github.com/danillodars/zenor-remote-desktop.git
cd zenor-remote-desktop
```

Dependências (Ubuntu 24.04+ ou Debian com FreeRDP 3):

```bash
sudo apt install build-essential cmake ninja-build pkgconf \
    qt6-base-dev qt6-declarative-dev qt6-l10n-tools \
    freerdp3-dev libwinpr3-dev libx11-dev openssl \
    libssh-dev libvterm-dev openssh-server openssh-sftp-server tmux xauth \
    qml6-module-qtquick qml6-module-qtquick-controls \
    qml6-module-qtquick-templates qml6-module-qtquick-layouts \
    qml6-module-qtquick-dialogs qml6-module-qtquick-window \
    qml6-module-qtqml qml6-module-qtqml-models \
    qml6-module-qtqml-workerscript qml6-module-qtcore \
    qml6-module-qt-labs-folderlistmodel qml6-module-qt-labs-settings \
    libsecret-tools fuse3
```

Build e testes:

```bash
cmake -S . -B build -G Ninja
ninja -C build
ctest --test-dir build --output-on-failure
./build/apps/desktop/zenor-remote-desktop
```

Há testes unitários (`tests/unit`), de ponta a ponta contra um servidor RDP
de teste e o `sshd` do OpenSSH (`tests/integration`) e da interface em pt-BR
e en-US (`tests/ui`). Detalhes em
[docs/building.md](docs/building.md).

## Arquitetura

```
apps/desktop/   Qt/QML: janelas, view-models, superfície da sessão
src/core/       Perfis, .rdp, linha de comando, histórico, confiança, diagnóstico
src/rdp/        Adaptador FreeRDP 3 (sessão, canais, área de transferência)
src/ssh/        SSH com a libssh: conexão, SFTP, chaves, túneis, importadores
src/terminal/   Emulação de terminal (libvterm), histórico, busca
src/input/      Scancodes, atalhos do MSTSC, roda do mouse, layouts de teclado
src/display/    Geometria multimonitor, resoluções e escala
src/devices/    Unidades compartilhadas (caminho real, volumes montados)
src/transfer/   Fila de transferências e segurança de caminhos
src/security/   Certificados e cofre de credenciais
src/platform/   X11 (captura de teclado, locks, layout)
```

A lógica de protocolo e as políticas ficam em bibliotecas C++ sem Qt; ver
[docs/architecture.md](docs/architecture.md).

## Segurança

- TLS nunca é desabilitado por padrão; troca de certificado gera alerta
  destacado.
- Arquivos `.rdp` de origem desconhecida passam por um aviso que lista os
  recursos pedidos (unidades, área de transferência, impressoras...), cada
  um com caixa para desmarcar.
- Senhas só no cofre do sistema (Secret Service), nunca em texto claro, em
  argumentos de processo ou em logs.
- A identidade de um servidor SSH é conferida antes de qualquer senha; uma
  identidade trocada nunca é aceita sem decisão explícita.
- O servidor não lê a área de transferência pelo terminal.
- A raiz do sistema nunca é compartilhada; pasta pessoal e "todas as
  unidades" exigem confirmação.

Política e reporte de vulnerabilidades: [SECURITY.md](SECURITY.md).

## Limitações conhecidas

Atalhos reservados pelo Wayland, RemoteApp integrado e o que depende de
política do servidor estão em [docs/limitations.md](docs/limitations.md).

## Licença

Apache-2.0 (ver [LICENSE](LICENSE)).
