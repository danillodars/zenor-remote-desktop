# Matriz enterprise

Estado dos recursos corporativos, com limites declarados. Nenhum item foi
validado em laboratório (Windows Server com RDS, RD Gateway e GPOs) até a
versão 0.2.0.

| Recurso | Estado | Limites conhecidos |
| --- | --- | --- |
| NLA/CredSSP sobre TLS | pronto; validado em host real na versão 0.1 | Kerberos depende da configuração de realm local; desligar a NLA desliga também a NLA estendida |
| Validação de certificado e fixação | pronto (teste de ponta a ponta) | o FreeRDP também fixa, em `~/.config/zenor-remote-desktop/freerdp` |
| Níveis de autenticação do MSTSC (0/1/2/3) | pronto | 3 pergunta como 2; 0 vindo de arquivo exige confirmação; troca de certificado sempre alerta |
| RD Gateway (HTTP com RPC de reserva) | código pronto | diálogo do MSTSC; método 2 ignora endereços locais; credenciais do gateway pedidas à parte, ou reaproveitadas com "Usar minhas credenciais do Gateway" |
| Farms RDS (`loadbalanceinfo`) e redirecionamento | código pronto | o FreeRDP segue o redirecionamento do servidor |
| Sessão de administração (`/admin`) | pronto | — |
| `/restrictedAdmin`, `/remoteGuard` | repassados ao FreeRDP | exigem Kerberos e configuração do servidor; não validados |
| RemoteApp | parcial | sem janelas integradas (RAIL); alias `\|\|app` mostra aviso e oferece a área de trabalho; programas comuns abrem na janela da sessão |
| Cartões inteligentes (PC/SC) | código pronto | exige `pcscd`; PIN pedido pelo diálogo de credenciais |
| Impressoras (CUPS) | código pronto | driver do lado do Windows conforme a política do servidor |
| Portas seriais | código pronto | só portas acessíveis ao usuário (grupo `dialout`) |
| USB, câmeras, WebAuthn | dependem do FreeRDP instalado | aparecem como indisponíveis quando a biblioteca não tem o canal |
| GPOs que bloqueiam redirecionamentos | respeitadas | o painel "Recursos desta sessão" mostra o que o servidor liberou |
| Arquivos `.rdp` publicados pelo RDS | prontos | aviso de confiança com as caixas de recursos; assinatura não verificada (removida se o arquivo mudar) |

## Roteiro de validação em laboratório (pendente)

1. RD Gateway com credenciais diferentes das do computador final;
   "ignorar para endereços locais"; reaproveitamento de credenciais.
2. RDS: coleção com farm (`loadbalanceinfo`), reconexão à mesma sessão,
   motivos de desconexão (administrador, tempo ocioso, outra conexão).
3. Cartão inteligente com leitor PC/SC homologado.
4. GPO bloqueando área de transferência e unidades: conferir o painel de
   recursos.
5. Arquivos `.rdp` assinados publicados pelo RD Web.
