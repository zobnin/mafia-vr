#!/usr/bin/env bash
# Only replace data when a game directory was explicitly passed.
set -euo pipefail
if (( $# < 1 || $# > 2 )); then
    echo "usage: $0 QUEST_SERIAL [DIRECTORY_CONTAINING_GAME_EXE]" >&2
    exit 2
fi
device=(adb -s "$1")
apk="$(dirname "$0")/app/build/outputs/apk/debug/app-debug.apk"
remote=/sdcard/Android/data/io.github.thefamilia.quest/files/data
if (( $# == 2 )); then
    python3 - "$apk" "$2" <<'PY'
import hashlib
import json
from pathlib import Path
import sys
from zipfile import ZipFile

with ZipFile(sys.argv[1]) as apk:
    modules = json.loads(apk.read("assets/modules.json"))
root = Path(sys.argv[2])
for mod in modules:
    path = root / mod["file"]
    if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != mod["sha256"]:
        sys.exit(f"{path} missing or different from the module used to build this APK")
if not (root / "a1.dta").is_file():
    sys.exit("Game archives missing. Pass the installed game directory.")
PY
fi
"${device[@]}" install -r "$apk"
if (( $# == 2 )); then
    # A tar stream handles Steam's thousands of loose audio files in one shell.
    "${device[@]}" shell "mkdir -p $remote"
    tar -C "$2" --mode='go+rX' -cf - . | "${device[@]}" shell -T "umask 022; cd $remote && tar -xf -"
    # Some versions of the headset OS leave adb-created directories owned
    # by shell and inaccessible to the application even under its files/.
    "${device[@]}" shell "if [ -O $remote ]; then chmod 755 $remote; fi"
fi
