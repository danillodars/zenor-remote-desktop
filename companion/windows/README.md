# Agente Windows (companion) — decisão de arquitetura

**Status: adiado** (decisão M1, conforme plano §6: "primeiro provar
limites da solução sem agente").

O agente só entra em desenvolvimento se, após as fases 3 e 4, os testes
contra Windows 11 e RDS demonstrarem lacuna concreta que os canais RDP
padrão (cliprdr com arquivos + redirecionamento de drive) não cobrem —
o caso candidato é drag-and-drop nativo *para dentro* de aplicativos
remotos arbitrários.

Requisitos já definidos para quando (e se) for construído:

- Consentimento explícito na instalação e por sessão; desinstalação limpa.
- Autenticação mútua com o cliente; comunicação por canal virtual RDP
  (sem porta de rede exposta por padrão).
- Sem privilégios administrativos permanentes para o básico.
- Identificação clara da sessão à qual está vinculado.
