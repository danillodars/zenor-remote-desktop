# Matriz de paridade com o MSTSC — roteiro manual

Roteiro do PRD (seção 13) para o que os testes automáticos não cobrem:
comportamento contra Windows real, ambientes gráficos e hardware.

Executar contra **Windows 11 Pro** e **Windows Server 2022+** em **GNOME
X11**, **GNOME Wayland** e **KDE Wayland**. Registrar por célula:
✅ aprovado, ⚠️ limitação documentada, ❌ reprovado (com observação).

Fazer o mesmo passo no MSTSC de um Windows ao lado ajuda a confirmar os
itens da seção 14 do PRD.

## Execuções registradas

### 13/12/2026, versão 0.4.3-1

Zorin OS 18.1, GNOME X11, FreeRDP 3.33.1, contra um Windows 11 real
(edição não informada). Executado e relatado pelo mantenedor; o resto do roteiro não foi executado.

| ID | Passo | Resultado |
| --- | --- | --- |
| CLP-01 | Copiar um texto no Linux antes de conectar e colar no Bloco de Notas | ✅ |
| CLP-06 | Soltar juntos dois arquivos de mesmo nome, de pastas diferentes | ✅ os dois chegam |
| SEG-02 | Conectar com senha salva e o chaveiro bloqueado, depois desbloquear | ✅ (cancelar o desbloqueio não foi testado) |

## Conexão e arquivos

| ID | Passo | Esperado | W11 | WS |
| --- | --- | --- | --- | --- |
| CON-02 | Digitar `servidor:3390` e Enter | conecta na porta 3390 | | |
| CON-03 | Conectar a 3 computadores e reabrir | os 3 no campo Computador, do mais recente ao mais antigo, com o último usuário | | |
| CON-05 | Mudar opções, conectar, fechar e reabrir o Zenor | opções da última conexão restauradas | | |
| RDP-01 | Dois cliques num `.rdp` no gerenciador de arquivos | aviso de confiança (arquivo de origem desconhecida), pedido de credenciais e conexão; a janela inicial aparece só por trás dos diálogos | | |
| RDP-03 | Abrir o `Default.rdp` de um Windows 11 | conecta com as mesmas opções | | |
| RDP-04 | Abrir um `.rdp`, mudar só a resolução e salvar | `diff` mostra só as linhas de largura/altura | | |
| RDP-07 | "Salvar como" e abrir o arquivo no MSTSC | abre sem aviso de formato, mesmas opções | | |
| RDP-08 | "Abrir com > Editar conexão..." num `.rdp` | abre nas opções, sem conectar | | |

## Credenciais e segurança

| ID | Passo | Esperado | W11 | WS |
| --- | --- | --- | --- | --- |
| SEG-01 | Logon com `DOMÍNIO\usuário`, `usuário@domínio` e `.\usuário` | os três funcionam | | |
| SEG-02 | "Lembrar-me" com senha errada, depois certa | nada salvo com a errada; salvo com a certa; próxima conexão sem pedir; "excluir" volta a pedir | | |
| SEG-02 | Bloquear o chaveiro do sistema e conectar com senha salva | a janela avisa que espera o cofre e continua respondendo; depois de desbloquear, conecta; cancelando, pede a senha | ✅ desbloqueando; falta cancelar | |
| — | Senha incorreta 2x | "As credenciais não funcionaram" e novo pedido; nenhuma tentativa automática extra | | |
| SEG-04 | Certificado autoassinado: Sim sem a caixa / Sim com a caixa | sem a caixa pergunta de novo; com a caixa não pergunta | | |
| SEG-05 | Trocar o certificado do servidor | alerta destacado, padrão "Não" | | |
| SEG-06 | Abrir `.rdp` com `drivestoredirect:s:*`, desmarcar "Unidades" | nenhuma pasta visível no Windows | | |
| SEG-09 | Servidor só com segurança RDP | mensagem clara; conecta só com a opção ligada em Avançado | | |

## Teclado

| ID | Passo | Esperado | W11 | WS |
| --- | --- | --- | --- | --- |
| TEC-01 | Modo padrão, tela inteira: Alt+Tab e tecla Windows | agem no remoto; em janela, agem no Linux | | |
| TEC-02 | Os dez atalhos da ajuda | cada um faz a função indicada | | |
| TEC-03 | Ctrl+Alt+End soltando Ctrl antes; depois digitar "a" | o Bloco de Notas recebe só "a" | | |
| TEC-04 | Ligar Caps Lock fora da sessão e voltar | remoto em maiúsculas | | |
| TEC-05 | Segurar uma seta numa planilha | movimento contínuo | | |
| TEC-06 | ABNT2: ç, ´ ^ ~, `/` do ABNT2, ponto do numpad; Pause; Print Screen | caracteres corretos; Pause não liga o Num Lock | | |
| TEC-07 | Layout ABNT2 local | Windows recebe "Português (Brasil ABNT)" na conexão | | |
| TEC-09 | Wayland: Alt+Tab em tela inteira | aviso na barra; atalhos alternativos funcionam | | |
| — | Alt+Tab local e soltar o Alt fora da janela | nenhuma tecla presa no remoto | | |

## Mouse

| ID | Passo | Esperado | W11 | WS |
| --- | --- | --- | --- | --- |
| MOU-01 | Passar sobre campo de texto, borda de janela e link | cursor de texto, redimensionar e mão | | |
| MOU-03 | Selecionar texto arrastando para fora da janela e soltar lá | a seleção termina no remoto | | |
| MOU-04 | 10 passos para baixo e 10 para cima, com mouse e touchpad | volta ao mesmo ponto | | |
| MOU-05 | Botões voltar/avançar no navegador remoto | funcionam | | |

## Tela

| ID | Passo | Esperado | W11 | WS |
| --- | --- | --- | --- | --- |
| TEL-01 | Conectar com os padrões | tela inteira na resolução nativa, barra visível por alguns segundos | | |
| TEL-02 | Sem resolução dinâmica nem smart sizing, reduzir a janela | barras de rolagem; texto nítido | | |
| TEL-04 | Arrastar a borda e soltar | o remoto assume o tamanho em até 1 s | | |
| TEL-05 | Ctrl+Alt+Break; maximizar | alterna tela inteira e o último modo em janela; maximizar fica em janela | | |
| JAN T1 | Tela inteira: "Minimizar" na barra; restaurar pela barra de tarefas | volta em tela inteira, no mesmo monitor; o Windows não muda de resolução (log: nenhuma "resolução pedida") | | |
| JAN T2 | Dois monitores, tela inteira: minimizar; restaurar | os dois monitores somem e voltam em tela inteira; só um item na barra de tarefas | | |
| JAN T3/T9 | Janela: maximizar; restaurar | janela maximizada com barra de título; restaurar volta ao tamanho e à posição de antes | | |
| JAN T4 | Maximizada: minimizar; restaurar | volta maximizada | | |
| JAN T5–T7 | Maximizada → Ctrl+Alt+Break → Ctrl+Alt+Break; depois o mesmo a partir da janela normal | volta maximizada; volta à janela normal de antes | | |
| JAN T8 | Abrir em tela inteira; Ctrl+Alt+Break | janela normal do tamanho calculado na abertura | | |
| JAN-09 | Sem resolução dinâmica e sem smart sizing: maximizar | área remota em 1:1, centralizada sobre o fundo da sessão | | |
| JAN-13/14 | Tela inteira com atalhos capturados: minimizar segurando Alt; restaurar | nenhuma tecla presa; atalhos voltam ao Windows sem clique | | |
| JAN-15 | Minimizar e derrubar a sessão (ou pedir senha) | a janela pede atenção na barra de tarefas, sem se abrir sozinha | | |
| TEL-07 | Derrubar a rede por 10 s | imagem escurecida, "Tentativa X de 20"; volta sem pedir senha | | |
| TEL-08 | Fechar a janela conectada | pergunta; ao confirmar, os programas continuam no servidor | | |
| TEL-09 | Outro usuário conecta por cima | "Outro usuário conectou-se..." | | |
| TEL-10 | Escalas 100/125/150/200% | imagem nítida, coordenadas certas | | |
| TEL-11 | 2 e 3 monitores, com e sem seleção de monitores | uma janela por monitor; o principal no lugar certo | | |

## Área de transferência e recursos

| ID | Passo | Esperado | W11 | WS |
| --- | --- | --- | --- | --- |
| CLP-01/04 | Texto com acentos e emoji, HTML, RTF, imagem, nos dois sentidos | conteúdo correto | | |
| CLP-01 | Copiar um texto no Linux antes de conectar e colar no Windows | o texto aparece | ✅ | |
| CLP-02 | Copiar uma imagem grande no remoto sem colar | nada trafega até colar no Linux | | |
| CLP-03 | GPO bloqueando a área de transferência | painel mostra "não liberado pelo servidor" | | |
| CLP-05 | Arquivos e pastas nos dois sentidos (Nautilus, Dolphin, Nemo) | cópia com progresso | | |
| CLP-06 | Arrastar arquivos e uma pasta para a sessão | pergunta uma vez; aparecem em `\\tsclient\Zenor` | | |
| CLP-06 | Soltar juntos dois arquivos de mesmo nome, de pastas diferentes | os dois chegam, o segundo com "(1)" no nome | ✅ | |
| REC-01/02 | Áudio e microfone | funcionam conforme as opções | | |
| REC-03 | Pasta pessoal, volume montado, pendrive conectado depois | aparecem no Windows com nomes legíveis | | |
| REC-04/05 | Impressora CUPS e cartão inteligente | disponíveis no Windows | | |
| REC-06 | Abrir "Recursos desta sessão" | estado de cada recurso | | |

## Corporativo

| ID | Passo | Esperado | W11 | WS |
| --- | --- | --- | --- | --- |
| ENT-01 | Conexão via RD Gateway com "ignorar para endereços locais" | usa o gateway só fora da rede local | | |
| ENT-02 | `/admin` | sessão de administração | | |
| ENT-03 | Coleção RDS com `loadbalanceinfo` | conecta no host da sessão | | |
| ENT-05 | `.rdp` de RemoteApp com `\|\|app` | aviso e opção de abrir a área de trabalho | | |

## Falhas e diagnóstico (PRD de robustez)

Ligar antes: Preferências > Diagnóstico > Gravar log de diagnóstico >
Sempre. Em cada falha, conferir também "Copiar detalhes" e Preferências >
Diagnóstico > "Relatório para o suporte" (sem a senha digitada).

| ID | Passo | Esperado | W11 | WS |
| --- | --- | --- | --- | --- |
| ROB-02/03 | Repetir a queda de 04/12/2026: FreeRDP 3.33.1 com a regra de `FreeRdpCompat` desligada (versão de teste) e o cache persistente já com entradas | "O computador remoto encerrou a conexão logo depois do logon", em até 10 s, sem reconectar | | |
| ROB-03 | Comparar com o MSTSC no mesmo caso (seção 12, itens 1 e 2) | anotar o texto e o código do MSTSC | | |
| FAL-01 | Senha errada | "Usuário ou senha incorretos" e novo pedido | | |
| FAL-02 | Conta sem permissão de logon remoto | mensagem de acesso negado, sem reconectar | | |
| FAL-03 | Certificado do servidor trocado | aviso de certificado alterado | | |
| ROB-04/05 | Desligar a rede do servidor no meio da sessão e religar depois de 3 tentativas | "Última falha: ..." na tela; reconecta | | |
| ROB-04 | Desligar o servidor no meio da sessão | tentativas com a causa; no fim, "Não foi possível reconectar" com o conselho da última causa | | |
| ROB-01 | Servidor com logon lento (GPO, perfil móvel) | fica em "Conectando..." até a área de trabalho aparecer; não conta como falha (seção 12, item 4) | | |
| DIA-02 | Procurar a senha nos arquivos de `~/.cache/zenor-remote-desktop/logs/` | não aparece | | |
| CMP-05 | Visualizador de Eventos do Windows depois da queda de ROB-02 | anotar o evento, para o reporte ao FreeRDP (seção 12, item 3) | | |

## Interface nova (PRD do redesenho)

Teste com usuários (seção 11 do PRD): 5 pessoas, 3 delas sem experiência
com acesso remoto, sem ajuda, gravando tempo e erros. Leitor de tela: Orca
ligado (Super+Alt+S no GNOME), só com o teclado.

| ID | Passo | Esperado | Resultado |
| --- | --- | --- | --- |
| T1 | Conectar a um computador pelo endereço passado pelo suporte | conecta em até 2 min, sem ajuda | |
| T2 | Fazer a conexão de T1 lembrar a senha e aparecer nas favoritas | estrela e "Lembrar neste computador" achados sem ajuda | |
| T3 | Compartilhar uma pasta e ligar o microfone | Editar conexão > Recursos, ou a busca de opções | |
| T4 | Mandar um arquivo para o Windows e achá-lo lá | arrastar para a sessão e abrir a unidade Zenor | |
| T5 | Entender um erro (computador desligado) e o que fazer | repete o conselho com as próprias palavras | |
| ACE-02 | Orca em T1 a T5 | cada controle é lido com nome e função; nada só por cor | |
| ACE-01 | Só o teclado em T1 a T5 | ordem de foco lógica, anel de foco visível em tudo | |
| VIS-05 | Trocar o tema do sistema com o Zenor aberto | o Zenor acompanha (com "Igual ao sistema") | |
| VIS-06 | Escala de 200% e fonte do sistema 25% maior | nada cortado na tela inicial, no editor e nos diálogos | |
| CRE-01 | Caps Lock ligado no pedido de senha, X11 e Wayland | aviso aparece (no Wayland, depois da primeira letra) | |

## SSH (PRD de conexões SSH)

Servidores: Ubuntu, Debian, um da família Red Hat, um Windows com OpenSSH
Server e um equipamento de rede antigo. Ambientes: GNOME Wayland, GNOME X11
e KDE.

| ID | Passo | Esperado | Resultado |
| --- | --- | --- | --- |
| SSH-01/02 | Conectar com senha a cada servidor | entra; a senha é lembrada só se pedido | |
| SSH-02 | Servidor com código de uso único | a pergunta do servidor aparece como ele a enviou | |
| SSH-05 | Comparar a impressão digital com `ssh-keygen -lf` no servidor | iguais; o `ssh` do sistema não pergunta de novo | |
| SSH-06 | Reinstalar ou trocar a chave do servidor | alerta; a ação padrão é não conectar | |
| SSH-09 | RDP para um Windows alcançado só por um servidor SSH | conecta; certificado e senha do Windows | |
| SSH-11/19 | Desligar a rede por 1 min, com e sem "Manter a sessão rodando" | com: o programa continua; sem: avisa que é sessão nova | |
| SSH-16 | Equipamento antigo | erro claro; com a opção ligada, conecta e a aba avisa | |
| SSH-20 | Chave `ed25519-sk` pelo agente do sistema | anotar se funciona | |
| TER-01 | htop, mc, vim, tmux e `vttest` (menus 1, 2, 3, 6) | sem defeito visual | |
| TER-02 | Acentos por tecla morta e um IME (ibus) | texto correto, inclusive a prévia | |
| TER-05 | Copiar ao selecionar e colar com o botão do meio (X11) | cola a seleção | |
| TER-17 | Comando de 30 s com a aba fora de foco, em bash, zsh e fish | notificação sem o texto do comando | |
| ABA-05 | Separar uma aba e juntá-la de volta; F11 | a sessão não cai | |
| ARQ-03 | Arrastar do Nautilus, Dolphin e Nemo, nos dois sentidos | arquivos e pastas inteiros | |
| ARQ-05 | Dois cliques num texto, editar e salvar | volta ao servidor; dono e permissões iguais | |
| TUN-05/06 | `xeyes` e um programa GTK, modo restrito e completo | abrem; no restrito, a área de transferência é negada | |
| LST-05 | Importar `.mxtsessions` e `MobaXterm.ini` reais, de mais de uma versão | 95% das sessões SSH conectam sem ajuste, fora a senha | |
| LST-07 | Abrir um link `ssh://` no navegador | pede confirmação | |
| NFR-22 | Orca e só o teclado em T1 a T11 | cada controle e o texto novo do terminal são lidos | |
| T1 a T11 | Cinco pessoas que usam o MobaXterm, sem ajuda | 90% das tarefas concluídas | |
