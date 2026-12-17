#!/bin/bash
# Instala as dependências de desenvolvimento do Zenor Remote Desktop
# (Ubuntu 24.04+ / derivados com FreeRDP 3).
set -euo pipefail

sudo apt update
sudo apt install -y \
    build-essential cmake ninja-build pkgconf \
    qt6-base-dev qt6-declarative-dev \
    qt6-l10n-tools libx11-dev openssl \
    freerdp3-dev libwinpr3-dev \
    libssh-dev libvterm-dev openssh-server openssh-sftp-server tmux xauth \
    qml6-module-qtquick qml6-module-qtquick-controls \
    qml6-module-qtquick-templates qml6-module-qtquick-layouts \
    qml6-module-qtquick-dialogs qml6-module-qtquick-window \
    qml6-module-qtqml qml6-module-qtqml-models \
    qml6-module-qtqml-workerscript qml6-module-qtcore \
    qml6-module-qt-labs-folderlistmodel qml6-module-qt-labs-settings \
    libsecret-tools

echo
echo "Dependências instaladas. Para compilar:"
echo "  cmake -S . -B build -G Ninja && ninja -C build"
echo "  ctest --test-dir build --output-on-failure"
echo "  ./build/apps/desktop/zenor-remote-desktop"
