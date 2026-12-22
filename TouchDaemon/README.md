# surface-touchd

Multi-touch for the Surface Pro 9 touchscreen on macOS.

BigSurface.kext gives one-finger touch by itself. For more fingers the touchscreen has to be switched
to a mode where it sends a raw image of the whole surface, about 100 times per second.
`surface-touchd` gets these images from the kext, finds the fingers in them and sends the positions
back. When it is not running, the touchscreen goes back to one finger.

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
- The stylus does not work yet.

## Files

- `touchd.cpp`: the daemon. `surface-touchd --replay <file> -v` processes a recording.
- `output.hpp`: rules for when fingers count as a pointer or as a gesture. `test_output.cpp` tests them.
- `record.cpp`: `sudo build/touchrec <seconds> <file>` records raw data (stop the daemon first).
- `package.sh`: makes the zip for a release.
- `compat/`: small replacements for things iptsd expects.

## Credits and license

The finger detection is [iptsd](https://github.com/linux-surface/iptsd) by the linux-surface project
(GPL-2.0-or-later), used unmodified. It uses [Eigen](https://eigen.tuxfamily.org) (MPL-2.0) and
[GSL](https://github.com/microsoft/GSL) (MIT). The files here are GPL-2.0-or-later as well.
