#!/bin/bash
# Copies the owner's unpacked expansions to the Vita: push-expansions.sh [XPack1 XPack2]; what is there already is skipped.
P=/mnt/d/BF1942-Vita; V() { bash $P/tools/vau.sh "$@" 2>&1; }
for m in ${@:-XPack1 XPack2}; do
  S=$P/user-inputs/BF1942/Mods/$m; D=ux0:data/bf1942/Mods/$m
  for d in $D $D/Archives $D/Archives/bf1942 $D/Archives/bf1942/levels; do V fs mkdir $d > /dev/null; done
  for f in $(cd $S; find . -type f | sed 's|^\./||' | sort); do
    to=$(echo "$f" | sed -E 's|^Archives/[Bb]f1942/|Archives/bf1942/|; s|/Levels/|/levels/|'); n=$(stat -c %s "$S/$f")
    V fs stat "$D/$to" | grep -q "\"bytes\":\"$n\"" && { echo "there  $m/$to"; continue; }
    t=$(date +%s); r=$(V fs upload --overwrite --yes --skip-hash "$S/$f" "$D/$to" | tail -1)
    V fs stat "$D/$to" | grep -q "\"bytes\":\"$n\"" && echo "copied $m/$to $((n >> 20)) MiB in $(($(date +%s) - t)) s" || echo "FAILED $m/$to: $(echo "$r" | cut -c1-200)"
  done
done
echo PUSHED
