# AppImage (fase 6 — alternativa ao .deb)

Planejado com `linuxdeploy` + plugin Qt:

```bash
cmake -S . -B build-appimage -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=/usr
DESTDIR=AppDir ninja -C build-appimage install
linuxdeploy --appdir build-appimage/AppDir --plugin qt --output appimage
```

Cautelas (plano §11):

- FreeRDP e seus plugins de canal (rdpsnd/pulse etc.) precisam ser
  embutidos com `LD_LIBRARY_PATH` correto — validar áudio e clipboard
  no AppImage especificamente.
- Integrações de sistema (Secret Service, portais, CUPS) dependem do
  host; documentar o que degrada fora de uma instalação nativa.
