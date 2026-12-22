# surface-touchd

Multi-touch and Surface Pen support for the Surface Pro 9 touchscreen on macOS.

BigSurface.kext gives one-finger touch by itself. For more fingers and the pen the touchscreen has to be switched
to a mode where it sends a raw image of the whole surface, about 100 times per second.
`surface-touchd` gets these images and the pen's signals from the kext, works out the positions and
sends them back. When it is not running, the touchscreen goes back to one finger.

## Install

From a release: unzip `surface-touchd-<version>.zip`, then in Terminal

    sudo zsh ~/Downloads/surface-touchd-<version>/install.sh

From source:

    ./build.sh
    sudo ./install.sh

`build.sh` needs Xcode's command line tools and downloads the libraries on the first run.
`install.sh` starts `surface-touchd` now and at every startup. Run it with `uninstall` at the end to remove it.
The log is `/var/log/surface-touchd.log`.

## What to expect

- One finger: tap, drag, double tap, hold for a right click.
- Two or more fingers: trackpad gestures. macOS applies them where the pointer is.
- Pen: hover, tap, draw with pressure. Hold the side button before touching for a right click. Fingers
  and palms are ignored while the pen is near the screen.
- The pen's eraser end acts as a middle click, because macOS is not told that it is an eraser.
- Tested with the pen of the Surface Book 1. Tilt is passed on for pens that have it, but not tested.

## Files

- `touchd.cpp`: the daemon. `surface-touchd --replay <file> -v` processes a recording.
- `output.hpp`: rules for when fingers count as a pointer or as a gesture. 
- `pen.hpp`: cleans up the pen's signal. `test_output.cpp` tests both.
- `record.cpp`: `sudo build/touchrec <seconds> <file>` records raw data (stop the daemon first).
- `package.sh`: makes the zip for a release.
- `compat/`: small replacements for things iptsd expects.

## Credits and license

The finger detection and the pen decoding are [iptsd](https://github.com/linux-surface/iptsd) by the linux-surface project
(GPL-2.0-or-later), used unmodified. It uses [Eigen](https://eigen.tuxfamily.org) (MPL-2.0) and
[GSL](https://github.com/microsoft/GSL) (MIT). The files here are GPL-2.0-or-later as well.
