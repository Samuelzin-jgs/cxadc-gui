#!/bin/bash
# Builds and installs a patched cx88 driver (cx88xx + cx8800) that can capture all
# 525 lines of an NTSC / PAL-M frame (720x525 interlaced) instead of the 480 active
# ones. Stock behaviour (720x480 and below) is unchanged.
# Run it again after every kernel update.
set -e
[ "$EUID" -eq 0 ] && { echo "Run as a normal user; the script calls sudo when needed."; exit 1; }
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PATCH="$HERE/cx88-fullraster.patch"
CACHE="${XDG_CACHE_HOME:-$HOME/.cache}/cx88-fullraster"
mkdir -p "$CACHE"

for KDIR in /usr/lib/modules/*/build; do
    KVER=$(basename "$(dirname "$KDIR")")
    BASE=${KVER%%-*}                       # 7.3.8-1-cachyos -> 7.3.8
    [[ $BASE == *.*.0 ]] && BASE=${BASE%.0}
    SRC="$CACHE/linux-$BASE"
    echo "==> $KVER (kernel source v$BASE)"
    if [ ! -d "$SRC/drivers/media/pci/cx88" ]; then
        rm -rf -- "$SRC"
        git clone -q --depth 1 --filter=blob:none --sparse -b "v$BASE" \
            https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git "$SRC" ||
            { echo "WARNING: could not fetch v$BASE source, skipping $KVER"; continue; }
        git -C "$SRC" sparse-checkout set --no-cone /drivers/media/pci/cx88/
    fi
    git -C "$SRC" checkout -q -- drivers/media/pci/cx88
    if ! git -C "$SRC" apply "$PATCH"; then
        echo "WARNING: patch does not apply to v$BASE, skipping $KVER"; continue
    fi
    B="$SRC/drivers/media/pci/cx88"
    LL=""; grep -q '^CONFIG_CC_IS_CLANG=y' "$KDIR/.config" && LL="LLVM=1"
    OPTS=(CONFIG_VIDEO_CX88=m CONFIG_VIDEO_CX88_MPEG= CONFIG_VIDEO_CX88_ALSA=
          CONFIG_VIDEO_CX88_BLACKBIRD= CONFIG_VIDEO_CX88_DVB= CONFIG_VIDEO_CX88_VP3054=)
    make -C "$KDIR" M="$B" $LL "${OPTS[@]}" clean >/dev/null
    if ! make -C "$KDIR" M="$B" $LL "${OPTS[@]}" modules; then
        echo "WARNING: build failed for $KVER, skipping"; continue
    fi
    sudo install -D -m644 "$B/cx88xx.ko" "/lib/modules/$KVER/updates/cx88-fullraster/cx88xx.ko"
    sudo install -D -m644 "$B/cx8800.ko" "/lib/modules/$KVER/updates/cx88-fullraster/cx8800.ko"
    sudo depmod -a "$KVER"
    git -C "$SRC" checkout -q -- drivers/media/pci/cx88
done

# Reload now if the cx88 driver is the one in use
if [ -d /sys/module/cx8800 ]; then
    echo "==> Reloading cx88"
    for m in cx88_blackbird cx88_dvb cx8802 cx88_alsa cx8800 cx88xx; do
        [ -d /sys/module/$m ] && sudo modprobe -r $m
    done
    sudo modprobe cx8800
    sudo modprobe -q cx88_alsa || true
fi
echo "Done. $(modinfo -n cx88xx)"
