# Compilação

## Dependências

Ubuntu 24.04+ (ou Debian com FreeRDP 3 disponível):

```bash
sudo apt install build-essential cmake ninja-build pkgconf \
    qt6-base-dev qt6-declarative-dev qt6-l10n-tools \
    freerdp3-dev libwinpr3-dev libx11-dev openssl \
    libssh-dev libvterm-dev \
    openssh-server openssh-sftp-server tmux xauth \
    qml6-module-qtquick qml6-module-qtquick-controls \
    qml6-module-qtquick-templates qml6-module-qtquick-layouts \
    qml6-module-qtquick-dialogs qml6-module-qtquick-window \
    qml6-module-qtqml qml6-module-qtqml-models \
    qml6-module-qtqml-workerscript qml6-module-qtcore \
    qml6-module-qt-labs-folderlistmodel qml6-module-qt-labs-settings \
    libsecret-tools fuse3
```

- `libsecret-tools` (comando `secret-tool`) habilita o cofre de senhas; sem
  ele o aplicativo funciona, mas não oferece "Lembrar-me".
- `qt6-l10n-tools` (`lrelease`) compila a tradução en-US; sem ele o
  aplicativo sai só em pt-BR e o teste `test_ui_smoke_en` é pulado.
- `openssl` e o servidor do FreeRDP (`freerdp3-dev` já traz
  `freerdp-server3`) são usados só pelo teste de ponta a ponta.
- `libssh-dev` (0.10 ou mais nova) e `libvterm-dev` são obrigatórias. Os
  testes de SSH usam o `sshd`, o `sftp-server`, o `tmux` e o `xauth`; sem o
  `sshd` eles aparecem como pulados. Instalar o `openssh-server` liga um
  serviço SSH neste computador: `sudo systemctl disable --now ssh` o
  desliga, e os testes continuam funcionando.
- `fuse3` permite colar no Linux arquivos copiados no Windows.

## Build

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
ninja -C build
ctest --test-dir build --output-on-failure
./build/apps/desktop/zenor-remote-desktop
```

Para abrir o build de desenvolvimento pelo menu, crie um lançador com
**outro nome** (por exemplo `~/.local/share/applications/zenor-dev.desktop`).
Um `~/.local/share/applications/zenor-remote-desktop.desktop` tem prioridade
sobre o do pacote instalado e, quando o build some, tira o Zenor do menu.

Opções de CMake:

| Opção | Padrão | Efeito |
| --- | --- | --- |
| `ZENOR_BUILD_DESKTOP` | ON | Compila o aplicativo Qt/QML |
| `ZENOR_BUILD_TESTS` | ON | Compila os testes unitários |
| `ZENOR_WERROR` | OFF | Avisos viram erros (usado no CI) |

## Testes

| Teste | O que cobre |
| --- | --- |
| `tests/unit/*` | Núcleo: log de diagnóstico (permissões, rotação, segredos, últimas linhas), tabela de contornos do FreeRDP, `.rdp` (fidelidade, padrões, chaves), linha de comando, histórico, unidades, aviso de confiança (aprovações por computador, impressão digital e registro dos arquivos próprios), atalhos do MSTSC, roda do mouse, layouts, cofre (com `secret-tool` simulado), formato e permissões do cache persistente de bitmaps, entradas `.desktop` (dois cliques num `.rdp` conectam) |
| `test_session_e2e` | Sessão real contra um servidor RDP de teste: certificado (PEM, SHA-256), teclado, Pause, Ctrl+Alt+Del, Caps Lock, roda, cursor, quadros, motivo de desconexão, rede perdida e reconexão, área de transferência por um canal `cliprdr` real (também depois de reconectar), arquivos copiados nos dois sentidos com as regras do Windows (capacidades de transferência por FileContents, lista de arquivos, leitura pelo FUSE), cache persistente lido e gravado pelo FreeRDP, certificado recusado, segurança antiga; sessão estabelecida só com o primeiro quadro, queda logo depois do logon, lista de chaves do cache persistente contra a tabela de contornos |
| `test_settings_mapper` | Perfil → configurações do FreeRDP, sem servidor: cada grupo de opções e cada regra de contorno |
| `test_ui_session_e2e` | A conexão pela janela real contra o servidor RDP de teste: "Conectar", credenciais, aviso de certificado (aparece mesmo quando o servidor responde antes de a janela da sessão existir), "Sim" conecta, "Não" encerra; queda logo depois do logon, reconexão que para depois de duas quedas, "Copiar detalhes", log de diagnóstico sem a senha; falha com qualquer aviso do QML |
| `test_ui_smoke`, `test_ui_smoke_en` | Carrega cada tela, seção do editor e diálogo nos temas claro e escuro (plataforma offscreen), mede o contraste dos pares de cores do tema (WCAG AA) e falha com qualquer aviso do QML; grava capturas em `build/apps/desktop/ui-snapshots*` |
| `test_terminal` | Emulação: cores, caracteres largos, histórico, redimensionamento, seleção, teclas, links, o que o servidor não pode ler, e entrada aleatória (`ZENOR_FUZZ_ROUNDS`, `ZENOR_FUZZ_SEED`) |
| `test_ssh_core`, `test_sftp` | Endereços, arquivos de conexão, `known_hosts`, `~/.ssh/config`, importadores, colagem, comandos com campos, macros; SFTP contra o `sftp-server` e contra um servidor malcomportado |
| `test_ssh_e2e` | `sshd` sem privilégios: cada forma de entrar, identidade, salto, proxies, túneis, X11, SFTP junto do terminal, queda, `tmux`, chaves, e o log sem segredos |
| `test_ui_ssh` | As telas de SSH pela janela real contra o mesmo `sshd`; grava capturas. `ZENOR_PERF=1` acrescenta as medições de desempenho e os 5 GB do PRD (precisa de 15 GB livres) |
| `theme_tokens` | Nenhuma cor (`#rrggbb` ou por nome) nem tamanho de fonte fixo no QML fora do `Theme.qml` (`scripts/check-theme-tokens.cmake`) |
| `test_rdp_review` | Aviso de confiança pelo `AppController` real, sem servidor: arquivo de origem desconhecida (com e sem a marca `zenor reviewed`), "Salvar" sem responder ao aviso, arquivos e favoritos gravados pelo usuário, arquivo alterado fora do Zenor, "Não perguntar novamente" e `/public` |
| `test_ui_startup` | A janela real aberta de cada jeito (última conexão, dois cliques num `.rdp`, `/edit`, `/v:`, RemoteApp): o computador chega ao campo e o primeiro diálogo (aviso de confiança, credenciais ou RemoteApp) aparece com a janela visível; tela inicial (Enter conecta ao endereço ou à única conexão filtrada, remover e desfazer, seções e "quando foi usada", Esc fecha o editor e depois a janela), editor com um controle para cada opção e gravação automática; falha com qualquer aviso do QML |

Os testes nunca usam a configuração do usuário (diretórios temporários).

Somente o núcleo (sem Qt — útil para CI rápido e ambientes mínimos):

```bash
cmake -S . -B build-core -G Ninja -DZENOR_BUILD_DESKTOP=OFF
ninja -C build-core && ctest --test-dir build-core
```

## Pacote Debian

O pacote de uma versão sai do CI (`package:deb`), a partir de uma tag
`vX.Y.Z`, e fica em `dist/`. Para testar um pacote localmente:

```bash
scripts/build-deb.sh   # pacote do HEAD em dist/
```

O script compila uma cópia limpa do commit numa pasta temporária: num
disco NTFS/exFAT todos os arquivos aparecem com permissões 777, e o
`dpkg-deb` recusa empacotar assim. Ver também
[packaging/debian/README.md](../packaging/debian/README.md).

### Dependências do pacote

As bibliotecas vinculadas entram sozinhas (`${shlibs:Depends}`). O que o
Zenor carrega ou executa em tempo de uso (módulos QML, plugins do Qt,
`secret-tool`, `xauth`, `puttygen`, `fusermount3`) não é detectado: tem de
ser escrito em `Depends`, em `packaging/debian/control`. Para conferir num
sistema limpo:

```bash
docker run --rm -v "$PWD:/z:ro" ubuntu:24.04 \
    bash /z/scripts/check-deb-install.sh /z/dist/<pacote>.deb
```

No CI, o job `package:install` faz o mesmo com o pacote recém-gerado.

## CI

O CI está descrito em `.gitlab-ci.yml` e roda no GitLab (num espelho ou
fork do repositório); no GitHub ele não é executado.

Em CI/CD > Schedules, crie um agendamento semanal para o `main`: ele roda
o job `compat:freerdp-latest`, que compila a última versão publicada do
FreeRDP e roda os testes contra ela (CMP-04).

## Notas de versão de dependências (plano §3)

- **FreeRDP:** mínimo 3.0; testado de 3.32.0 a 3.33.1 (o do Ubuntu 24.04
  com atualizações; a faixa fica em `src/core/FreeRdpCompat.cpp`, e a ajuda
  avisa quando a versão carregada está fora dela). Defeitos conhecidos do
  FreeRDP e o que o Zenor desliga em cada versão ficam na mesma tabela. Arrastar arquivos para a sessão exige 3.16+ (registro de
  unidade com a sessão aberta); em versões anteriores a interface avisa.
  Opções mais novas (certificado em PEM, Remote Credential Guard, WebAuthn)
  são ligadas só quando a biblioteca as tem. Debian 12 traz FreeRDP 2 —
  sem suporte.
- **Qt:** mínimo 6.4 (testado contra 6.4.2 do Ubuntu noble).
- **Compilador:** GCC 13+ ou Clang 16+ (C++20).

## Formatação

O CI usa o clang-format 18 com o `.clang-format` do projeto:

```bash
clang-format-18 -i $(git ls-files '*.cpp' '*.h')
```
