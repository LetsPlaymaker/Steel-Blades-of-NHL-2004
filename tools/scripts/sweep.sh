#!/bin/bash
# Runs each mode tour once on the hidden desktop and writes a summary.
cd "$(dirname "$0")/../.."; ROOT="$(pwd -W 2>/dev/null || pwd)"
OUT=work/logs/sweep
S=$ROOT/tools/scripts
SUM=$OUT/summary.txt
for t in "$@"; do
  f=tools/tours/$t.tour; [ -f $f ] || f=$S/$t.tour
  waits=$(awk '$1=="wait"{s+=$2} END{print int(s)}' $f)
  steps=$(grep -vc '^#' $f)
  dur=$((50 + waits + steps*3))
  grep -q "^padscript" $f && dur=$((dur + 90))
  extra=""
  case $t in pad-*|menu-stick*|intro-skip) extra="STEELBLADES_TESTPAD=1";; esac
  case $t in *-stats|*-fresh) extra="STEELBLADES_PROBE_DOCUMENTS=$ROOT/work/saves/classic-fresh-$(date +%s)";; esac
  for i in $(seq 1 120); do
    free=$(powershell -NoProfile -Command "[int]((Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory/1024)" | tr -dc '0-9')
    [ "${free:-0}" -ge 1200 ] && break
    [ $i -eq 1 ] && echo "$t: waiting for free memory (${free} MB)" >> $OUT/waits.txt
    sleep 60
  done
  for i in $(seq 1 30); do tasklist //FI "IMAGENAME eq nhl2004.exe" | grep -qi nhl2004 || break; sleep 5; done
  if tasklist //FI "IMAGENAME eq nhl2004.exe" | grep -qi nhl2004; then echo "$t: SKIPPED, a game is still running" >> $SUM; continue; fi
  env $extra STEELBLADES_TEST=menutour STEELBLADES_TOUR_FILE=$ROOT/$f dotnet run --project src/SteelBlades.Cli -- probe classic $dur > $OUT/$t.probe.txt 2>&1
  L=work/profiles/classic/game/steelblades-d3d8.log
  cp $L $OUT/$t.log
  done_=$(grep -c "menu tour done" $L)
  serr=$(grep -c "script error" $L)
  crash=$(grep -ci "crash\|unhandled exception" $L)
  exited=$(grep -ci "exited" $OUT/$t.probe.txt)
  broken=$(grep -o "broken images [1-9][0-9]*:[^[]*" $L | sort -u | head -3 | tr '\n' ';')
  errs=$(grep "^test: .*->" $L | grep -i " ERR\|error\|undefined\|fail" | grep -v "broken images" | cut -c1-200 | head -3 | tr '\n' ';')
  echo "$t: ${dur}s done=$done_ scripterr=$serr crash=$crash exited=$exited | $broken | $errs" >> $SUM
done
echo SWEEP-FINISHED >> $SUM
