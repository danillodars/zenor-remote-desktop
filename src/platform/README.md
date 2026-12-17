# src/platform

Integração com o ambiente gráfico (`X11Integration`):

- captura do teclado (grab do X11) com liberação ao perder o foco; o
  servidor X libera o grab se o Zenor travar;
- estado de Caps/Num/Scroll Lock (indicadores do XKB) para sincronizar com
  o remoto;
- layout XKB ativo (`_XKB_RULES_NAMES` e grupo atual).

Sem X11 (Wayland ou build sem libX11), as funções respondem que não podem
e a interface avisa. A inibição de atalhos do Wayland
(`keyboard-shortcuts-inhibit`) ainda não foi implementada; ver
`docs/limitations.md`.
