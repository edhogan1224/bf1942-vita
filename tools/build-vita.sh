set -u
. /mnt/d/BF1942-Vita/tools/env.sh
B=$P/out/vita; mkdir -p $B
# A first word "joinfile" makes a test build that reads join.txt (never one to give out); without it, a release.
J=OFF; if [ "${1:-}" = joinfile ]; then J=ON; shift; fi
cmake -S $P/vita -B $B -G Ninja -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake -DCMAKE_BUILD_TYPE=Release -DBF_JOIN_FILE=$J || exit 1
cmake --build $B --parallel 2 -- -k 0 "$@"
