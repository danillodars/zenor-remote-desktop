#!/bin/bash
# Confere, num sistema limpo, se o .deb traz sozinho tudo de que o Zenor
# precisa: instala só com as dependências obrigatórias (o pior caso) e
# procura bibliotecas, programas e módulos que faltem.
#
# Instala pacotes: rode num contêiner descartável, nunca no seu computador.
#   docker run --rm -v "$PWD:/z:ro" ubuntu:24.04 \
#       bash /z/scripts/check-deb-install.sh /z/dist/zenor-remote-desktop_X_amd64.deb
set -euo pipefail

if [ ! -e /.dockerenv ] && [ -z "${CI:-}" ]; then
    echo "Rode dentro de um contêiner descartável (ver o início deste arquivo)." >&2
    exit 2
fi
deb=$(realpath "$1")
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq --no-install-recommends "$deb" >/tmp/apt.log 2>&1 || { tail -40 /tmp/apt.log; exit 1; }

failed=0
fail() { echo "FALTA: $*"; failed=1; }

for program in zenor-remote-desktop secret-tool puttygen xauth fusermount3; do
    command -v "$program" >/dev/null || fail "programa $program"
done
plugins=$(dpkg -L libqt6gui6t64 libqt6gui6 qt6-qpa-plugins qt6-wayland 2>/dev/null | grep '/platforms/.*\.so$' | sort -u || true)
for name in libqxcb libqwayland; do
    grep -q "$name" <<<"$plugins" || fail "plugin $name do Qt"
done
while read -r file; do
    missing=$(ldd "$file" 2>/dev/null | grep 'not found' || true)
    [ -z "$missing" ] || fail "bibliotecas de $file: $missing"
done < <(command -v zenor-remote-desktop; echo "$plugins"; find /usr/lib -path '*qt6/qml*' -name '*.so')

# Abre a interface: módulo QML ausente derruba a abertura ou vira aviso.
home=$(mktemp -d)
status=0
HOME=$home XDG_RUNTIME_DIR=$home LANG=C.UTF-8 QT_QPA_PLATFORM=offscreen \
    timeout 8 zenor-remote-desktop >/tmp/zenor.log 2>&1 || status=$?
[ "$status" -eq 124 ] || fail "a janela não ficou aberta (código $status)"
if grep -E 'is not installed|not found|cannot load|Cannot load|\.qml:' /tmp/zenor.log; then
    fail "erros ao abrir a interface"
fi

[ "$failed" -eq 0 ] && echo "Pacote completo: nada falta depois da instalação."
exit "$failed"
