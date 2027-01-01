#!/bin/bash
# Pull the Vita's crash/bug reports off the card for evaluation.
#   collect-reports.sh            -> fetch reports/*.log and *.jpg into out/sessions/reports/<date>/
#   collect-reports.sh --cores    -> also fetch each psp2core-*.psp2dmp a report names (large)
# Reads only; writes nothing to the card. Uses the bridge (tools/vau.sh).
set -u
P=/mnt/d/BF1942-Vita
V() { bash "$P/tools/vau.sh" "$@" 2>&1; }
cores=0; [ "${1:-}" = "--cores" ] && cores=1
stamp=$(date +%Y%m%d-%H%M%S)
out="$P/out/sessions/reports/$stamp"; mkdir -p "$out"

# The report files on the card (report_NN.log + README.txt + seen.txt).
names=$(V fs list ux0:data/bf1942/reports | grep -oE '"name"[: ]*"[^"]+"' | sed -E 's/.*"name"[: ]*"([^"]+)"/\1/')
if [ -z "$names" ]; then echo "no reports folder on the card (ux0:data/bf1942/reports): nothing to collect"; exit 0; fi

got=0
for n in $names; do
  case "$n" in
    report_*.log|report_*.jpg|README.txt) V fs download "ux0:data/bf1942/reports/$n" "$out/$n" >/dev/null && got=$((got+1)) ;;
  esac
done
echo "collected $got file(s) into $out"

# One-line summary per report: build, reason, and any crash file it names.
echo "---- summary ----"
for f in "$out"/report_*.log; do
  [ -e "$f" ] || continue
  b=$(grep -m1 '^build:' "$f" | cut -c1-70)
  r=$(grep -m1 '^reason:' "$f" | cut -c1-120)
  printf "%-20s %s | %s\n" "$(basename "$f")" "${b:-build: ?}" "${r:-reason: ?}"
done

# Optionally fetch the system crash dumps the reports name (psp2core-*.psp2dmp, tens of MB each).
if [ "$cores" = 1 ]; then
  echo "---- crash dumps ----"
  for core in $(grep -rhoE 'psp2core-[A-Za-z0-9._-]+\.psp2dmp' "$out" | sort -u); do
    V fs download "ux0:data/$core" "$out/$core" | tail -1 | cut -c1-160
  done
  echo "parse a dump with: tools/crash.sh vita/bf_play.elf   (point --elf at the matching build)"
fi
