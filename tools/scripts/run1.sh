#!/bin/bash
# One tour in the foreground: wait for RAM (max 4 min), run, summarize. Usage: [SB_PROFILE=steelblades] run1.sh <tour> [seconds]
cd "$(dirname "$0")/../.."; ROOT="$(pwd -W 2>/dev/null || pwd)"
t=$1; OUT=work/logs/sweep; f=tools/tours/$t.tour
dur=${2:-$((50 + $(awk '$1=="wait"{s+=$2} END{print int(s)}' $f) + $(grep -vc '^#' $f)*3))}
grep -q "^padscript" $f && [ -z "$2" ] && dur=$((dur + 90))
extra=""
case $t in pad-*|menu-stick*|intro-skip) extra="STEELBLADES_TESTPAD=1";; esac
case $t in *-stats|*-fresh) extra="STEELBLADES_PROBE_DOCUMENTS=$ROOT/work/saves/classic-fresh-$(date +%s)";; esac
for i in $(seq 1 8); do
  free=$(powershell -NoProfile -Command "[int]((Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory/1024)" | tr -dc '0-9')
  [ "${free:-0}" -ge 1200 ] && break; echo "waiting for RAM ($free MB)"; sleep 30
done
tasklist //FI "IMAGENAME eq nhl2004.exe" | grep -qi nhl2004 && { echo "$t: a game is still running"; exit 1; }
env $extra STEELBLADES_TEST=menutour STEELBLADES_TOUR_FILE=$ROOT/$f dotnet run --project src/SteelBlades.Cli -- probe ${SB_PROFILE:-classic} $dur > $OUT/$t.probe.txt 2>&1
L=work/profiles/${SB_PROFILE:-classic}/game/steelblades-d3d8.log; cp $L $OUT/$t.log
echo "$t: ${dur}s free=${free}MB done=$(grep -c 'menu tour done' $L) crash=$(grep -c '^crash: exception' $L) $(grep -i 'exited\|HUNG' $OUT/$t.probe.txt) last=$(grep '^test: step' $L | grep -o 'screen fe/[^ ]*' | tail -1)" | tee -a $OUT/summary.txt
grep "^test: .*->" $L | grep -v "opens screen" | cut -c1-220
