#!/bin/bash
# Installs the cxadc driver (happycube/cxadc-linux3) and cxadc-gui on Arch/CachyOS.
# Run it again after every kernel update.
set -e
SRC="${1:-$HOME/cxadc-linux3}"
[ "$EUID" -eq 0 ] && { echo "Run as a normal user; the script calls sudo when needed."; exit 1; }
if [ ! -d "$SRC" ]; then
    echo "==> Downloading cxadc-linux3 into $SRC"
    git clone https://github.com/happycube/cxadc-linux3.git "$SRC"
fi
cd "$SRC"

# Build and install for every kernel that has headers installed
for KDIR in /usr/lib/modules/*/build; do
    KVER=$(basename "$(dirname "$KDIR")")
    LL=""; grep -q '^CONFIG_CC_IS_CLANG=y' "$KDIR/.config" 2>/dev/null && LL="LLVM=1"
    echo "==> Building cxadc for $KVER $LL"
    make -C "$KDIR" M="$PWD" $LL clean >/dev/null || true
    if make -C "$KDIR" M="$PWD" $LL modules; then
        sudo make -C "$KDIR" M="$PWD" $LL modules_install
        sudo depmod -a "$KVER"
    else
        echo "WARNING: build failed for $KVER (skipping)"
    fi
    make -C "$KDIR" M="$PWD" $LL clean >/dev/null || true
done
make CC=cc leveladj levelmon

echo "==> Installing tools into /usr/local/bin"
sudo install -m755 leveladj levelmon /usr/local/bin/
for f in utils/cx*; do sudo install -m755 "$f" /usr/local/bin/; done

echo "==> Installing configuration (cx88 blacklist + udev rules)"
sudo install -m644 cxadc.conf /etc/modprobe.d/cxadc.conf
sudo install -m644 cxadc.rules /etc/udev/rules.d/60-cxadc.rules
# Let the 'video' group change the parameters in /sys without sudo (for the GUI)
sudo tee /etc/udev/rules.d/61-cxadc-perms.rules >/dev/null <<'R'
ACTION=="add", SUBSYSTEM=="cxadc", RUN+="/bin/sh -c 'chgrp video /sys/class/cxadc/%k/device/parameters/* && chmod g+w /sys/class/cxadc/%k/device/parameters/*'"
R
sudo udevadm control --reload-rules

echo "==> Building and installing the GUI (cxadc-gui)"
GUI_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
( cd "$GUI_DIR" && qmake6 && make -j"$(nproc)" )
sudo install -m755 "$GUI_DIR/cxadc-gui" /usr/local/bin/cxadc-gui
sudo install -m644 "$GUI_DIR/packaging/cxadc-gui.desktop" /usr/share/applications/cxadc-gui.desktop
sudo sed -i 's|^Exec=.*|Exec=/usr/local/bin/cxadc-gui|' /usr/share/applications/cxadc-gui.desktop
sudo install -Dm644 "$GUI_DIR/packaging/cxadc-gui.png" /usr/share/icons/hicolor/256x256/apps/cxadc-gui.png
sudo install -Dm644 "$GUI_DIR/packaging/cxadc-gui.svg" /usr/share/icons/hicolor/scalable/apps/cxadc-gui.svg

echo "==> Replacing the cx88 driver with cxadc"
sudo modprobe -r cx8800 cx88_alsa cx8802 cx88xx 2>/dev/null || true
sudo modprobe -r cxadc 2>/dev/null || true
sudo modprobe cxadc
sleep 1
ls -l /dev/cxadc* && echo "OK! cxadc installed."
id -nG | grep -qw video || echo "WARNING: add your user to the video group: sudo usermod -aG video $USER"
