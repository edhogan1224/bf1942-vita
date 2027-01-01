#!/bin/bash
P=/mnt/d/BF1942-Vita; export TMPDIR=$P/out/temp TMP=$P/out/temp TEMP=$P/out/temp PYTHONDONTWRITEBYTECODE=1
set -e
cmake -S $P/pc -B $P/out/pc -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C $P/out/pc -j2
cd $P/out/temp && $P/out/pc/test_engine
