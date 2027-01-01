set -u
. /mnt/d/BF1942-Vita/tools/env.sh
B=$P/out/vita; mkdir -p $B
cmake -S $P/vita -B $B -G Ninja -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake -DCMAKE_BUILD_TYPE=Release || exit 1
cmake --build $B --parallel 2 -- -k 0 "$@"
