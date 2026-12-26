#!/bin/sh
# Install / check / uninstall the Windows installer under Wine in a throw-away prefix. Exit 0 = pass.
# WINEDLLOVERRIDES=winemenubuilder.exe=d keeps Wine from copying the shortcuts into the Linux desktop menus.
set -e
R=$(cd "$(dirname "$0")/.." && pwd); V=$(cat "$R/VERSION"); S=$R/windows/build/th-d72-emulator-setup-$V.exe
P=$(mktemp -d); export WINEPREFIX=$P/prefix WINEDEBUG=-all WINEDLLOVERRIDES=winemenubuilder.exe=d
wineboot -i >/dev/null 2>&1
U=$WINEPREFIX/drive_c/users/$(whoami); for d in Desktop Documents Downloads Music Pictures Videos Templates; do [ -L "${U:?}/$d" ] && unlink "${U:?}/$d" && mkdir "${U:?}/$d"; done
E="$WINEPREFIX/drive_c/Program Files (x86)/Microsoft/Edge/Application"; mkdir -p "$E"; cp "$WINEPREFIX/drive_c/windows/system32/notepad.exe" "$E/msedge.exe"   # stand-in Edge
I="$U/AppData/Local/Programs/TH-D72 Emulator"; fail=0; c() { if eval "$1"; then echo "PASS $2"; else echo "FAIL $2"; fail=1; fi; }
wine "$S" /S; sleep 2
c '[ -s "$I/th-d72-emulator.html" ] && cmp -s "$I/th-d72-emulator.html" "$R/dist/th-d72-emulator.html"' 'page installed per user'
c '[ -f "$I/Uninstall.exe" ] && [ -f "$I/th-d72.ico" ] && [ -f "$I/LICENSE.txt" ]' 'uninstaller, icon, licence'
c 'strings -el "$U/AppData/Roaming/Microsoft/Windows/Start Menu/Programs/TH-D72 Emulator/TH-D72 Emulator.lnk" | grep -q -- "--app=\"file:///C:/users/.*/TH-D72%20Emulator/th-d72-emulator.html\""' 'Start menu shortcut opens an Edge app window'
c '[ -f "$U/Desktop/TH-D72 Emulator.lnk" ]' 'Desktop shortcut'
c 'wine reg query "HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\THD72Emulator" >/dev/null 2>&1' 'Apps & features entry'
wine "$I/Uninstall.exe" /S; sleep 3
c '[ ! -e "$I" ] && [ ! -e "$U/Desktop/TH-D72 Emulator.lnk" ]' 'uninstall removes files and shortcuts'
c '! wine reg query "HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\THD72Emulator" >/dev/null 2>&1' 'uninstall removes the registry entry'
wineserver -k 2>/dev/null || true; rm -rf "${P:?}"; exit $fail
