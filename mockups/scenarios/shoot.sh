#!/bin/sh
# Снимки мокапов через Edge без окна: sh shoot.sh <файл.html> <имя> [state] [theme]
cd "$(dirname "$0")"
mkdir -p shots
EDGE="/c/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"
f="$1"; name="$2"; s="${3:-selected}"; t="${4:-dark}"
url="file:///$(cygpath -m "$PWD/$f")?s=$s&theme=$t"
"$EDGE" --headless=new --disable-gpu --hide-scrollbars --force-device-scale-factor=1 \
  --window-size=1440,900 --screenshot="$(cygpath -w "$PWD/shots/$name.png")" "$url" >/dev/null 2>&1
echo "shots/$name.png"
