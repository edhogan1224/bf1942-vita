#!/bin/bash
# Copies the owner's unpacked game data to the Vita: push-game.sh <map> [<map> ...]; what is there already is skipped.
P=/mnt/d/BF1942-Vita; V() { bash $P/tools/vau.sh "$@" 2>&1; }; S=$P/user-inputs/BF1942/Mods/bf1942; D=ux0:data/bf1942/Mods/bf1942
for d in ux0:data/bf1942/Mods $D $D/Archives $D/Archives/bf1942 $D/Archives/bf1942/levels; do V fs mkdir $d > /dev/null; done
put() {
  local n=$(stat -c %s "$S/$1") r
  V fs stat "$D/$1" | grep -q "\"bytes\":\"$n\"" && { echo "there  $1"; return; }
  local t=$(date +%s); r=$(V fs upload --overwrite --yes --skip-hash "$S/$1" "$D/$1" | tail -1)
  V fs stat "$D/$1" | grep -q "\"bytes\":\"$n\"" && echo "copied $1 $((n >> 20)) MiB in $(($(date +%s) - t)) s" || echo "FAILED $1: $(echo "$r" | cut -c1-200)"
}
for f in init.con lexiconAll.dat contentCrc32.con; do put $f; done
for f in $(cd $S; ls Archives/*.rfa Archives/bf1942/*.rfa | sort); do put $f; done
for m in "$@"; do for f in $(cd $S/Archives/bf1942/levels; ls | grep -iE "^$m(_0[0-9]+)?\.rfa$"); do put Archives/bf1942/levels/$f; done; done
echo PUSHED
