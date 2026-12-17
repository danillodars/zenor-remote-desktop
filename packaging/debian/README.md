# Empacotamento Debian

Os arquivos deste diretório formam o `debian/` do pacote. Para gerar um
`.deb` de homologação:

```bash
scripts/build-deb.sh   # pacote do HEAD em dist/
```

O script compila uma cópia limpa do commit numa pasta temporária (o
`dpkg-deb` recusa pastas com permissões 777, como as de um disco
NTFS/exFAT). Num disco Linux, o fluxo direto também funciona:

```bash
# na raiz do repositório
ln -snf packaging/debian debian
dpkg-buildpackage -us -uc -b
```

O pacote de uma versão sai do job `package:deb` do CI, a partir de uma tag
`vX.Y.Z` (PRD de robustez, ENG-02), em `dist/`.

O CI (`.gitlab-ci.yml`) executa esse mesmo fluxo em imagens limpas de
Debian stable e Ubuntu LTS, que é o caminho oficial de release — builds
locais servem apenas para teste.

Notas:

- `3.0 (native)` enquanto o projeto não publica tarballs separados;
  migrar para `3.0 (quilt)` quando houver releases upstream.
- O repositório APT assinado (fase 6 do plano) consumirá os artefatos
  gerados pelo job `package` do CI.
