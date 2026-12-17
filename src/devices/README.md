# src/devices

`DriveRedirection`: decide quais pastas e unidades vão para a sessão, pelo
caminho real (symlinks resolvidos):

- a raiz do sistema nunca é compartilhada;
- pasta pessoal (`%`) e "todas as unidades" (`*`) exigem confirmação;
- `*` = volumes montados agora em `/media/<usuário>`, `/run/media/<usuário>`,
  `/media` e `/mnt`, mais os conectados depois (`DynamicDrives`);
- letras de unidade do Windows são ignoradas, com aviso;
- cada unidade recebe um nome legível no Windows (acentos transliterados).

Áudio, impressoras, cartões inteligentes, portas seriais, câmeras e USB
são ligados nas settings do FreeRDP (`src/rdp/FreeRdpSession.cpp`); a
aplicação enumera as portas seriais acessíveis.
