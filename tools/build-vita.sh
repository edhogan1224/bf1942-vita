set -u
. /mnt/d/BF1942-Vita/tools/env.sh
B=$P/out/vita; mkdir -p $B
# First words "joinfile" (reads join.txt) and "datadir=ux0:data/<name>" (another data folder) make test builds,
# never ones to give out; without them, a release.
J=OFF; T=; while :; do case "${1:-}" in joinfile) J=ON; shift;; datadir=*) T=${1#datadir=}; shift;; *) break;; esac; done
cmake -S $P/vita -B $B -G Ninja -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake -DCMAKE_BUILD_TYPE=Release -DBF_JOIN_FILE=$J -DBF_TEST_DATA=$T || exit 1
cmake --build $B --parallel 2 -- -k 0 "$@"
