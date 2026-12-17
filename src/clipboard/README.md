# src/clipboard

Formatos da área de transferência (plano §4.4), em C++ puro e testável:

- `ClipboardContent` — conteúdo neutro multi-formato (texto UTF-8,
  fragmento HTML, RTF, imagem DIB, lista de arquivos) e os formatos
  anunciados pelo computador remoto (`RemoteClipboardFormats`).
- `HtmlFormat` — empacota/desempacota o "HTML Format" (CF_HTML) do
  Windows, com cabeçalho de offsets e marcadores de fragmento.
- `DibFormat` — converte entre DIB (CF_DIB/CF_DIBV5, payload do
  clipboard) e arquivo BMP completo, calculando `bfOffBits` para
  paletas e máscaras BI_BITFIELDS.

O transporte pelo canal cliprdr fica em `src/rdp/CliprdrBridge`: do
remoto chega só a lista de formatos; os dados são pedidos quando um
aplicativo local cola (`RemoteMimeData` na GUI). Arquivos usam a camada de
arquivos do FreeRDP (FUSE para colar no Linux).
