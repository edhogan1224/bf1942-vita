#!/bin/bash
# Newest crash file on the Vita, read against a build: crash.sh <elf in out/vita> [lines]
P=/mnt/d/BF1942-Vita; export PYTHONDONTWRITEBYTECODE=1 TMPDIR=$P/out/temp; . $P/tools/env.sh; cd $P/out/temp
N=$(bash $P/tools/vau.sh fs list ux0:data | grep -oE 'psp2core-[^"]*psp2dmp"' | tr -d '"' | sort | tail -1); echo "$N"
bash $P/tools/vau.sh fs download ux0:data/$N $P/out/temp/core.dmp | tail -1 | cut -c1-160
python3 -I /mnt/d/TDU-Vita/external/psp2-tooling/devkit/parse_core.py core.dmp --elf ../vita/$1 --stack-depth 80 2>&1 | c++filt | cut -c1-200 | head -${2:-60}
