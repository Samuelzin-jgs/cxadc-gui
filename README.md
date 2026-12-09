# cxadc-gui

A Qt6 graphical interface for the [cxadc](https://github.com/happycube/cxadc-linux3) driver, which turns
Conexant CX2388x PCI/PCIe capture cards into a high-speed RF ADC (used by projects like vhs-decode,
ld-decode and hifi-decode).

## Features

- **All driver parameters** in `/sys/class/cxadc/cxadcN/device/parameters/`:
  - `vmux`: physical input (0–3)
  - `audsel`: external audio mux on the GPIO pins (-1, 0–3)
  - `level`: digital gain (0–31), and `sixdb`: extra +6 dB gain
  - `center_offset`: DC center (0–255)
  - `tenbit`: 8-bit raw or 16-bit filtered
  - `tenxfsc`: sample rate (modes 0/1/2, or a custom value in MHz/Hz), with the effective rate and
    PLL limits computed for you
  - `crystal`: crystal frequency (28.6 / 40 / 50 / 54 MHz presets)
  - `latency`: PCI latency timer
- Applies a parameter as soon as you change it. The monitor reopens the device so the new value takes effect.
- **Live level monitor**: min/max, DC offset, clipping, measured sample rate, waveform and histogram
- **Automatic gain adjustment**, using the same algorithm as `leveladj`
- **PAL/NTSC video preview** through `ffplay`
- **Recording** of raw samples (`.u8` / `.u16`), with an optional duration
- **Boot defaults**: saves the parameters to a udev rule (`/etc/udev/rules.d/99-cxadc-params.rules`)
- **Driver switching** between `cxadc` and `cx88` (V4L2) on the fly, plus a choice of which one loads at boot
- Multiple card support (`cxadc0`, `cxadc1`, …)

## AppImage (any distro)

Download `cxadc-gui-x86_64.AppImage` from the [latest release](https://github.com/Samuelzin-jgs/cxadc-gui/releases/latest):

```bash
chmod +x cxadc-gui-x86_64.AppImage
./cxadc-gui-x86_64.AppImage
```

The AppImage contains only the GUI. The cxadc kernel module still has to be installed:
see below, or the [cxadc-linux3](https://github.com/happycube/cxadc-linux3) instructions.
For writing parameters without a password, the udev rule from `install-cxadc.sh` is recommended;
without it, every change asks for a password through `pkexec`.

## Installation (Arch / CachyOS)

Dependencies:

```bash
sudo pacman -S --needed base-devel git qt6-base linux-headers   # or the headers package for your kernel
```

`ffmpeg` is optional and only used for the video preview.

Then:

```bash
git clone https://github.com/Samuelzin-jgs/cxadc-gui.git
cd cxadc-gui
./install-cxadc.sh
```

The script:

1. downloads `cxadc-linux3` into `~/cxadc-linux3` if it is not there yet;
2. builds and installs the module for **every** kernel with headers installed, detecting kernels
   built with clang (`LLVM=1`, as on CachyOS) automatically;
3. installs `leveladj`, `levelmon` and the `cx*` helper scripts into `/usr/local/bin`;
4. installs the cx88 blacklist and the udev rules, including one that lets the `video` group
   change the parameters without sudo;
5. builds and installs the GUI (`/usr/local/bin/cxadc-gui`, plus a menu entry);
6. replaces `cx88` with `cxadc` right away, without a reboot.

Your user must be in the `video` group:

```bash
sudo usermod -aG video $USER
```

Run the script again after every kernel update.

### GUI only

```bash
qmake6 && make
./cxadc-gui
```

## Notes

- The driver only applies the parameters when `/dev/cxadcN` is **opened**, so changes take effect on the next capture.
- `latency` and `audsel` are only applied when the module loads. Save them as boot defaults and use "Reload cxadc module".
- Only one program can have the device open at a time (monitor, recording, ffplay or leveladj).

## Credits

Driver: [happycube/cxadc-linux3](https://github.com/happycube/cxadc-linux3) and its contributors.
