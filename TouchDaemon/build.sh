#!/bin/zsh
# Builds surface-touchd and touchrec into build/. Needs only Xcode's command line tools.
# The first run downloads the pinned versions of iptsd, Eigen and GSL into build/deps.
set -e
cd ${0:a:h}
IPTSD=86ac2dec6080d74196cf3bf4090f3c1a53df5ccd
EIGEN_SHA256=e4de6b08f33fd8b8985d2f204381408c660bffa6170ac65b68ae1bd3cd575c0a
D=build/deps; K=../BigSurface/BigSurface/SurfaceTouchHostController

fetch() {   # name, URL, tar flag, sha256 (optional)
  [ -d $D/$1 ] && return
  echo "Downloading $1"
  rm -rf $D/$1.part; mkdir -p $D/$1.part
  curl -fsSL -o $D/$1.tar "$2"
  if [ -n "$4" ] && [ "$(shasum -a 256 $D/$1.tar | cut -d' ' -f1)" != "$4" ]; then echo "Wrong checksum for $1"; exit 1; fi
  tar x$3f $D/$1.tar -C $D/$1.part --strip-components 1
  mv $D/$1.part $D/$1; rm $D/$1.tar
}
fetch iptsd https://github.com/linux-surface/iptsd/archive/$IPTSD.tar.gz z
fetch gsl https://github.com/microsoft/GSL/archive/refs/tags/v4.2.2.tar.gz z
fetch eigen https://github.com/mesonbuild/wrapdb/releases/download/eigen_5.0.1-1/eigen-5.0.1.tar.bz2 j $EIGEN_SHA256

# Runs on macOS 11 and later, on CPUs with AVX2 (every Surface this is for).
export MACOSX_DEPLOYMENT_TARGET=11.0
clang++ -arch x86_64 -std=c++17 -O3 -march=x86-64-v3 -DNDEBUG -Wall -I . -I compat -I $K -isystem $D/iptsd/src -isystem $D/eigen -isystem $D/gsl/include touchd.cpp -framework IOKit -framework CoreFoundation -o build/surface-touchd
codesign -f -s - build/surface-touchd 2>/dev/null
clang++ -std=c++17 -O2 -Wall -I $K record.cpp -framework IOKit -framework CoreFoundation -o build/touchrec
clang++ -std=c++17 -O1 -I $K test_output.cpp -o build/test_output
build/test_output
echo "Built build/surface-touchd. Install it with: sudo $PWD/install.sh"
