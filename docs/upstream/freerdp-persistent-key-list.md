# Reporte ao FreeRDP: lista de chaves do cache persistente (rascunho)

**Situação:** rascunho para abrir uma issue em
<https://github.com/FreeRDP/FreeRDP/issues> (PRD de robustez, CMP-05).
Ainda não enviado. Antes de enviar: confirmar o item 3 do PRD (Visualizador
de Eventos do Windows) e anexar o log de um Windows real, sem dados do
usuário.

Do lado do Zenor, o contorno está em `src/core/FreeRdpCompat.cpp`
(`freerdp-persistent-key-list`): com o FreeRDP 3.33.1 ou mais novo, o
cache persistente fica desligado. Quando houver versão corrigida e
validada contra um Windows, preencha `firstFixed` nessa tabela; o teste
`lista_de_chaves_do_cache_persistente_confere_com_a_tabela`
(`tests/integration/test_session_e2e.cpp`) falha enquanto a tabela e o
FreeRDP discordarem.

---

## Título

Persistent Key List PDUs carry totalEntriesCacheX = cache capacity since
3.33.1; Windows drops the connection right after logon

## Texto (em inglês, para a issue)

**Version:** 3.33.1 (Ubuntu 24.04 package 3.33.1), also 3.34.1 and master
as of 2026-12-04. 3.32.2 and 3.33.0 are fine.

**Server:** Windows (RDP with TLS), connection with
`/bitmap-cache-persist` (`BitmapCachePersistEnabled`) and a persistent cache
file that already has entries (any second connection to the same host).

**What happens:** logon succeeds and the server closes the connection about
0.1 s later, before the first graphics update, without a Set Error Info
PDU. Disabling the persistent bitmap cache, or downgrading to 3.32.2, makes
the connection work.

**Cause:** `rdp_send_client_persistent_key_list_pdu`
(`libfreerdp/core/activation.c`) now sets the totals to the cache
capacities and never to the number of keys:

```c
info.totalEntriesCache0 =
    (UINT16)MIN(UINT16_MAX, settings->BitmapCacheV2CellInfo[0].numEntries);
/* ... the same for caches 1 to 4: 600, 600, 65535, 4096, 2048 by default */
info.keyCount = keyCount;
```

and then splits the keys into PDUs of 169 with `rdp_persist_update`, each
PDU repeating those totals. In 3.32.2 the totals were set to the number of
keys actually sent (`info.totalEntriesCacheX = info.numEntriesCacheX`).

[MS-RDPBCGR] 2.2.1.17.1 defines `totalEntriesCacheX` as the total number of
entries for cache X that will be sent in all the Persistent Key List PDUs
of the sequence. With 400 keys, 3.33.1 announces 72879 (600 + 600 + 65535 +
4096 + 2048), and Windows drops the connection.

Client debug log of a connection with 400 keys (3.33.1):

```
[DEBUG][com.freerdp.core.activation] - [rdp_send_client_persistent_key_list_pdu]: persistentKeyList count: 400
[DEBUG][com.freerdp.core.activation] - [rdp_send_client_persistent_key_list_pdu]: numEntriesCache: [0]: 0 [1]: 0 [2]: 0 [3]: 0 [4]: 0
[DEBUG][com.freerdp.core.activation] - [rdp_send_client_persistent_key_list_pdu]: totalEntriesCache: [0]: 600 [1]: 600 [2]: 65535 [3]: 4096 [4]: 2048
```

**Related:** with an empty cache file, 3.33.1 sends no Persistent Key List
PDU at all (the loop runs zero times), although `BitmapCachePersistEnabled`
is set. FreeRDP's own server (libfreerdp-server3 3.33.1) then reaches
`CONNECTION_STATE_ACTIVE` but logs "Unexpected client message in state
CONNECTION_STATE_ACTIVE, missing flag
FINALIZE_SC_SYNCHRONIZE_PDU|FINALIZE_SC_FONT_MAP_PDU" and the peer's
`Activate` callback never sends updates; the client waits forever.

The FreeRDP server also does not validate the totals
(`rdp_recv_client_persistent_key_list_pdu` only checks the sum against
262144), which is why the regression passes FreeRDP's own server.

**Suggested fix:** compute `totalEntriesCacheX` from the keys that will
actually be sent (distribute `keyCount` over the caches respecting each
capacity, as 3.32.2 did) and repeat those totals in every PDU of the
sequence; keep sending one PDU (with zero entries) when the cache is empty;
optionally, make the server reject a sequence whose `numEntriesCacheX` do
not add up to `totalEntriesCacheX`.

**Reproduction without Windows:** the Zenor test above connects twice to a
libfreerdp-server3 server with a 400-key cache and compares
"persistentKeyList count" with the sum of "totalEntriesCache".
