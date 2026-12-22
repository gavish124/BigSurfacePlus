#!/bin/zsh
# sudo ./install.sh             install surface-touchd and start it now and at every startup
# sudo ./install.sh uninstall   stop and remove it (touch goes back to one finger)
set -e
L=local.surface-touchd; BIN=/usr/local/libexec/surface-touchd; PLIST=/Library/LaunchDaemons/$L.plist
[ $EUID -eq 0 ] || { echo "Run this with sudo."; exit 1; }
cd ${0:a:h}
if launchctl print system/$L >/dev/null 2>&1; then
  launchctl bootout system/$L || true
  for i in {1..50}; do launchctl print system/$L >/dev/null 2>&1 || break; sleep 0.1; done
fi
if [ "$1" = uninstall ]; then rm -f $PLIST $BIN; echo "Removed."; exit 0; fi
[ -z "$1" ] || { echo "usage: install.sh [uninstall]"; exit 2; }
SRC=surface-touchd; [ -f $SRC ] || SRC=build/surface-touchd
[ -f $SRC ] || { echo "surface-touchd is not built, run build.sh first."; exit 1; }
[ "$(sysctl -n hw.optional.avx2_0 2>/dev/null)" = 1 ] || { echo "This CPU is not supported (no AVX2)."; exit 1; }
plutil -lint -s $L.plist
mkdir -p /usr/local/libexec
install -o root -g wheel -m 755 $SRC $BIN
install -o root -g wheel -m 644 $L.plist $PLIST
xattr -c $BIN $PLIST       # files from a browser download carry a quarantine mark
launchctl bootstrap system $PLIST
sleep 4
case "$(ioreg -l -w0 | grep -oE '"TouchMultitouch" = [A-Za-z]*' | awk '{print $3}')" in
  Yes) echo "Installed. Multi-touch is on." ;;
  No)  echo "Installed, but multi-touch did not turn on yet. See /var/log/surface-touchd.log" ;;
  *)   echo "Installed, but the touchscreen driver is not running."
       echo "It needs a BigSurface.kext with Surface Pro 9 touch support. Update it, then restart." ;;
esac
