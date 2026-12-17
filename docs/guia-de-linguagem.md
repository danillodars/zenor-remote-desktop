# Guia de linguagem da interface

Regras para todo texto que aparece na interface do Zenor, em pt-BR (texto
original, no código) e en-US (`i18n/zenor_en_US.ts`). Requisito LNG-01 do
redesenho da interface.

## Princípios

1. **Fale com a pessoa, no presente.** "Digite a senha de servidor01",
   não "A senha deverá ser informada".
2. **Uma ideia por frase, frases curtas.** Texto de ajuda de uma opção: uma
   linha. Dica "?" (`ZHelpTip`): no máximo três frases.
3. **Botões dizem a ação: verbo + objeto.** "Conectar", "Tentar de novo",
   "Copiar detalhes", "Salvar na lista". Nunca "OK" ou "Sim/Não" quando a
   ação pode ser dita.
4. **Erros: o que aconteceu + o que fazer.** Título de uma linha; conselho
   em até duas frases; sem culpar a pessoa ("Usuário ou senha incorretos",
   não "Você digitou a senha errada"). Código, categoria e nome de
   biblioteca vão só em "Detalhes técnicos".
5. **Diga onde fica.** Ao mandar mudar uma opção, use o caminho na
   interface: "Editar conexão > Segurança e rede".
6. **Não prometa o que não acontece.** Opção indisponível diz o motivo em
   uma frase ("Indisponível: este computador tem um monitor só.").

## Glossário

| Use | Não use | Observação |
| --- | --- | --- |
| computador remoto, computador | host, máquina, servidor | "servidor" só quando for um servidor de fato (gateway, servidor de licenças, SSH) |
| conexão | perfil, favorito, sessão salva | Uma conexão salva fica na lista; as favoritas têm estrela |
| sessão | conexão (para a janela aberta) | A janela com o Windows, do conectar ao desconectar |
| senha | credencial, credenciais | "usuário e senha" quando forem os dois |
| usuário | nome de usuário, login, conta | "conta" só para a conta do Windows ("conta da empresa", "conta local") |
| entrar | fazer logon, autenticar | "logon" fica só em textos técnicos e na dica |
| cofre de senhas | Secret Service, chaveiro, keyring | O nome do programa (gnome-keyring, KWallet) só na solução |
| pastas e unidades | unidades redirecionadas | No Windows elas aparecem em "Este Computador" |
| arquivos enviados | staging, pasta de transferência | O caminho `\\tsclient\Zenor` vai na explicação e em "Copiar caminho" |
| gateway | Gateway RD, RD Gateway, TS Gateway | A dica explica o que é |
| tela inteira | full screen, modo de tela cheia | |
| identidade do computador | certificado (no texto principal) | "certificado" no detalhe e na dica |
| servidor (no SSH) | host, máquina, nó | No SSH, "servidor" é o termo certo |
| servidor de salto | bastion, jump host, ProxyJump | "bastion" é encontrado pela busca de opções |
| túnel | port forwarding, redirecionamento de porta | O caminho é desenhado: "Este computador, porta 5433 → servidor → banco:5432" |
| chave | identidade, arquivo PEM, par de chaves | "chave pública" e "chave privada" quando a diferença importa |
| frase de proteção | passphrase, senha da chave | |
| identidade do servidor | host key, fingerprint | "impressão digital" é o que se compara |
| digitar em vários terminais | MultiExec, broadcast | O nome do MobaXterm fica na busca de opções |

## Termos técnicos

NLA, TLS, RemoteFX, bitmap, Gateway de Área de Trabalho Remota, CredSSP,
`\\tsclient` e códigos de erro aparecem só:

- na dica "?" de uma opção e no nome do MSTSC ("No Windows: ...");
- entre parênteses depois do termo simples, quando a pessoa precisa
  reconhecê-lo ("Pedir a senha antes de abrir a sessão (NLA)");
- em "Detalhes técnicos", no relatório para o suporte e no log.

## Nomes do Windows

Cada opção do editor tem título em linguagem simples. O nome que a opção
tem na Conexão de Área de Trabalho Remota do Windows aparece na dica ("No
Windows: Experiência > Reconectar se a conexão cair") e é encontrado pela
busca de opções, para quem vem do MSTSC.

## Maiúsculas, pontuação e formatação

- Só a primeira palavra em maiúscula, em títulos, botões e menus
  ("Nova conexão", "Segurança e rede").
- Frase completa termina com ponto; rótulo, botão e título não.
- Reticências ("...") só em item de menu que abre uma janela para
  completar a ação ("Renomear...", "Exportar como .rdp...").
- Aspas retas (`"`) para citar outro texto da interface.
- Teclas por extenso com "+": Ctrl+Alt+End, Alt+Page Up.
- Marcadores `%1`, `%2` para valores; nada de montar frases por pedaços.

## en-US

As mesmas regras, em inglês americano, com os termos da interface em
inglês do Windows quando houver ("This PC", "Remote Desktop Users",
"Start > Sign out"). Glossário: computer / remote computer, connection,
session, password, user name, sign in, password vault, folders and drives,
sent files, gateway, full screen.

## Conferência

- `scripts/i18n-update.py` não deixa texto sem tradução (0 pendentes ao
  fim de cada marco, NFR-13).
- O teste `test_ui_smoke_en` carrega cada tela em en-US.
- Textos novos passam por este guia na revisão do código.
