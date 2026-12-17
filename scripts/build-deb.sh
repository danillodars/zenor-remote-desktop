#!/bin/sh
# Gera o .deb do commit atual (HEAD) e o grava em dist/ (PRD de robustez,
# ENG-05). O pacote oficial sai do CI, a partir de uma tag (ENG-02); este
# script é para testar o pacote localmente.
#
# A compilação roda numa cópia limpa do commit (git archive), numa pasta
# temporária: o dpkg-deb recusa pastas com permissões 777, que é o que um
# disco NTFS/exFAT montado mostra para todo arquivo do projeto. Alterações
# não commitadas não entram no pacote.
#
# Uso: scripts/build-deb.sh   (precisa de debhelper e das dependências de
#                              compilação de packaging/debian/control)
set -eu

root=$(git -C "$(dirname "$0")/.." rev-parse --show-toplevel)
work=$(mktemp -d "${TMPDIR:-/tmp}/zenor-deb-XXXXXX")
trap 'rm -rf "$work"' EXIT

if [ -n "$(git -C "$root" status --porcelain --untracked-files=no)" ]; then
    echo "Aviso: há alterações não commitadas; o pacote usa só o que está no HEAD." >&2
fi

git -C "$root" archive --format=tar --prefix=src/ HEAD | tar -x -C "$work"
cd "$work/src"
ln -snf packaging/debian debian
dpkg-buildpackage -us -uc -b
mkdir -p "$root/dist"
cp "$work"/*.deb "$root/dist/"
ls -l "$root/dist/"
