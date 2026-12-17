#!/usr/bin/env bash
# Замер для «минимальных требований» на сайте (Linux): память и процессор ZAVIRIA вместе с её помощниками
# (нейросеть, голос, перевод), видеопамять, место на диске. Запуск: tools/measure.sh [секунды=120]
# Пока идёт замер — пользуйся программой как обычно (музыка, разговор с Ави), чтобы попали и пики.
set -euo pipefail
SECS="${1:-120}"
PID="$(pgrep -xo ZAVIRIA || true)"
[ -n "$PID" ] || { echo "ZAVIRIA не запущена" >&2; exit 1; }
EXE="$(readlink -f "/proc/$PID/exe")"; DIR="$(dirname "$EXE")"
TICK="$(getconf CLK_TCK)"; CORES="$(nproc)"

tree() { local p="$1"; echo "$p"; for c in $(cat /proc/"$p"/task/*/children 2>/dev/null); do tree "$c"; done; }
rss_kb() { local s=0 r; for p in $(tree "$PID"); do r=$(awk '/^VmRSS/ {print $2}' /proc/"$p"/status 2>/dev/null || echo 0); s=$((s + ${r:-0})); done; echo "$s"; }
own_kb() { awk '/^VmRSS/ {print $2}' /proc/"$PID"/status; }
cpu_ticks() { local s=0 t; for p in $(tree "$PID"); do t=$(awk '{print $14 + $15}' /proc/"$p"/stat 2>/dev/null || echo 0); s=$((s + ${t:-0})); done; echo "$s"; }
vram_mb() { command -v nvidia-smi >/dev/null || { echo 0; return; }
            nvidia-smi --query-compute-apps=pid,used_memory --format=csv,noheader,nounits 2>/dev/null |
            awk -v pids=" $(tree "$PID" | tr '\n' ' ') " -F', ' 'index(pids, " "$1" ") {s += $2} END {print s + 0}'; }

echo "Замер $SECS с, процесс $PID ($EXE)…"
sumR=0; maxR=0; sumO=0; maxO=0; maxC=0; sumC=0; maxV=0; n=0
prev=$(cpu_ticks); prevT=$(date +%s%N)
for ((i = 0; i < SECS; i++)); do
    sleep 1
    [ -d /proc/"$PID" ] || { echo "Программа закрылась — замер прерван" >&2; break; }
    r=$(rss_kb); o=$(own_kb); v=$(vram_mb); now=$(cpu_ticks); t=$(date +%s%N)
    c=$(( (now - prev) * 10000000000000 / TICK / (t - prevT) / CORES )) # сотые доли процента от всего процессора
    prev=$now; prevT=$t
    sumR=$((sumR + r)); ((r > maxR)) && maxR=$r
    sumO=$((sumO + o)); ((o > maxO)) && maxO=$o
    sumC=$((sumC + c)); ((c > maxC)) && maxC=$c
    ((v > maxV)) && maxV=$v
    n=$((n + 1))
done
((n > 0)) || exit 1
disk=$(du -sm "$DIR" 2>/dev/null | cut -f1)
models=$(du -sm "$DIR/models" 2>/dev/null | cut -f1 || echo 0)
pct() { printf "%d.%02d%%" $(($1 / 100)) $(($1 % 100)); }
cat <<REPORT

## Замер ZAVIRIA на Linux ($(date +%F))
Система: $(. /etc/os-release; echo "$PRETTY_NAME"), ядро $(uname -r), $XDG_SESSION_TYPE, $XDG_CURRENT_DESKTOP
Процессор: $(sed -n 's/^model name[[:space:]]*: //p' /proc/cpuinfo | head -1) ($CORES потоков)
ОЗУ всего: $(free -m | awk '/^Mem/ {print $2}') МБ; видеокарта: $(command -v nvidia-smi >/dev/null && nvidia-smi --query-gpu=name --format=csv,noheader | head -1 || lspci | grep -m1 -iE 'vga|3d' | sed 's/.*: //')

| Что | В среднем | Пик |
|---|---|---|
| Память: сама программа | $((sumO / n / 1024)) МБ | $((maxO / 1024)) МБ |
| Память: вместе с нейросетью и голосом | $((sumR / n / 1024)) МБ | $((maxR / 1024)) МБ |
| Процессор (от всего) | $(pct $((sumC / n))) | $(pct $maxC) |
| Видеопамять | — | ${maxV} МБ |
| Место на диске (с моделями) | $disk МБ | модели: $models МБ |
REPORT
