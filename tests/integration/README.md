# Testes de integração

## `test_session_e2e` (automático, no CTest)

Servidor RDP de teste feito com a biblioteca de servidor do FreeRDP
(`freerdp-server3`), no mesmo processo, só em `127.0.0.1`. A sessão real
do Zenor (`FreeRdpSession`) conecta a ele e o teste confere:

- certificado autoassinado: um pedido de confirmação, com o SHA-256 certo,
  validade e "autoridade não confiável";
- recusa do certificado vira "certificado recusado";
- teclado (tecla, Ctrl+Alt+Del pelo Delete estendido, Pause com a sequência
  E1 1D 45, nunca Num Lock), Unicode, sincronização de Caps/Num Lock;
- roda vertical (-120) e horizontal (+120) como o servidor lê;
- botão "voltar" do mouse;
- cursor remoto (forma 32x32 com ponto quente) e quadros;
- fim da sessão com motivo do servidor (outra conexão assumiu);
- queda de rede vira "rede perdida" e o mesmo objeto reconecta;
- área de transferência por um canal `cliprdr` real (o servidor de teste
  faz o papel do `rdpclip`): Monitor Ready, listas de formatos, texto do
  servidor buscado só ao colar e texto local entregue com CRLF; repetido
  no mesmo objeto depois de `stop`/`start`;
- cache persistente de bitmaps preparado pelo Zenor lido pelo FreeRDP do
  sistema, e um cache gravado pelo FreeRDP (v3 mantido, v2 trocado);
- servidor que só aceita a segurança RDP antiga: recusado por padrão,
  aceito com a permissão explícita.

## `test_ui_session_e2e` (automático, no CTest)

A janela real do Zenor (`Main.qml` e `SessionWindow.qml`, plataforma
"offscreen") contra um servidor de teste mínimo (só TLS, sem canais), que
responde em poucos milissegundos:

- "Conectar", credenciais e OK abrem a janela da sessão, e o aviso de
  identidade do computador aparece com o certificado do servidor;
- "Sim" fecha o aviso e a sessão conecta; "Não" encerra a tentativa com a
  mensagem de erro;
- um aviso pedido antes de a janela da sessão existir espera por ela.

Até a 0.2.2-1 o aviso se perdia quando o servidor respondia antes de a
janela ficar pronta (na rede local, uns 50 ms), e a janela ficava em
"Conectando..." com a sessão parada à espera da resposta. Só é compilado
com o aplicativo desktop.

O certificado do servidor é gerado pelo `openssl` antes dos testes. A
configuração usada por eles fica num diretório temporário (nada vai para
`~/.config`).

## Planejado

1. **Laboratório Windows** (PRD FUN-02): Windows 11 Pro e Windows Server
   2022+, com RDS, RD Gateway e GPOs, para o roteiro de
   `tests/manual/checklist.md`.
2. **Cofre real:** `SecretToolStore` contra um gnome-keyring numa sessão
   D-Bus própria. Hoje o teste unitário usa um `secret-tool` simulado
   (`tests/unit/fake/secret-tool`).
