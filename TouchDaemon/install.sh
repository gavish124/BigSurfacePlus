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
[ -x build/surface-touchd ] || { echo "surface-touchd is not built, run build.sh first."; exit 1; }
plutil -lint -s $L.plist
mkdir -p /usr/local/libexec
install -o root -g wheel -m 755 build/surface-touchd $BIN
install -o root -g wheel -m 644 $L.plist $PLIST
launchctl bootstrap system $PLIST
sleep 4
launchctl print system/$L | grep -E '^[[:space:]](state|pid|last exit code) =' || true
echo "Installed. Multi-touch on: $(ioreg -l -w0 | grep -oE '"TouchMultitouch" = [A-Za-z]*' | awk '{print $3}')"
