#!/bin/zsh
# Makes build/surface-touchd-<version>.zip for a GitHub release. Run build.sh first.
set -e
cd ${0:a:h}; VERSION=$(<../Scripts/version.txt); N=surface-touchd-$VERSION; D=build/$N
[ build/surface-touchd -nt touchd.cpp ] && [ build/surface-touchd -nt output.hpp ] && [ build/surface-touchd -nt pen.hpp ] || { echo "Run build.sh first."; exit 1; }
rm -rf $D $D.zip; mkdir -p $D/licenses
cp build/surface-touchd install.sh local.surface-touchd.plist $D/
cp ../LICENSE.txt $D/licenses/BigSurface-GPL-3.0.txt
cp build/deps/iptsd/LICENSE $D/licenses/iptsd-GPL-2.0.txt
cp build/deps/eigen/COPYING.MPL2 $D/licenses/Eigen-MPL-2.0.txt
cp build/deps/gsl/LICENSE $D/licenses/GSL-MIT.txt
cat > $D/README.txt <<END
surface-touchd $VERSION: multi-touch and Surface Pen for the Surface Pro 9 touchscreen on macOS

Before you start: use a BigSurface.kext with Surface Pro 9 touch support. One finger should
already work. This adds two-finger scrolling, pinching, the other trackpad gestures and the pen.

Install: open Terminal, type "sudo zsh " (with the space at the end), drag install.sh from this
folder into the Terminal window and press Return. It asks for your password.
It starts by itself from then on.

Remove: the same, with " uninstall" at the end of the line.

Only tested on a Surface Pro 9 (Intel), with the pen of the Surface Book 1. Not tested with sleep.
The pen's eraser end does not erase.

Source code and problems: https://github.com/gavish124/BigSurfacePlus (folder TouchDaemon)
Libraries: iptsd (github.com/linux-surface/iptsd), Eigen 5.0.1, Microsoft GSL 4.2.2.
Licenses are in the licenses folder.
END
(cd build && zip -qrX $N.zip $N)
echo "$PWD/$D.zip"; shasum -a 256 $D.zip | cut -d' ' -f1
