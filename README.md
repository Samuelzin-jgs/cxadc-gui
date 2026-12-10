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
- **cx88 capture format** for NTSC / PAL-M: 720x480 (stock), 720x486 (SMPTE active picture) or
  720x525 (full frame with VBI), always interlaced. It is applied to the driver, so every V4L2 app
  that doesn't pick its own size gets it. 486 and 525 lines need the patched driver below.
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

## Patched cx88 driver: 486 and 525 lines (optional)

The stock `cx88` V4L2 driver never captures more than 480 lines on NTSC / PAL-M.
`cx88-fullraster/` contains a small patch for `cx88xx` and `cx8800` that allows up to **720x525**:

| Format  | What you get                                                            |
|---------|-------------------------------------------------------------------------|
| 720x480 | Stock active picture (unchanged)                                        |
| 720x486 | SMPTE 486-line active picture: the window grows 4 lines up and 2 down   |
| 720x525 | The whole frame, starting right after vsync: VBI lines included         |

```bash
./cx88-fullraster/install-cx88-fullraster.sh
```

It fetches the matching cx88 source for every installed kernel (from the stable kernel tree),
applies the patch, builds and installs the modules into `/lib/modules/<kernel>/updates/`, and
reloads the driver if it's in use. Run it again after every kernel update.
To go back to the stock driver, delete `/lib/modules/*/updates/cx88-fullraster` and run `sudo depmod -a`.

Limits of the hardware: the CX2388x video decoder blanks everything outside the picture, so the
VBI lines come out black (no sync, no teletext/closed caption data), and the width stays at 720.
For the real full raster (910x525 at 4×fsc with sync, blanking and burst), use cxadc with
`tenxfsc = 14318181`.

`fullraster_vdelay` (module parameter of `cx88xx`, default 2) sets where the 525-line window starts.

## Notes

- The driver only applies the parameters when `/dev/cxadcN` is **opened**, so changes take effect on the next capture.
- `latency` and `audsel` are only applied when the module loads. Save them as boot defaults and use "Reload cxadc module".
- Only one program can have the device open at a time (monitor, recording, ffplay or leveladj).

## Credits

Driver: [happycube/cxadc-linux3](https://github.com/happycube/cxadc-linux3) and its contributors.
