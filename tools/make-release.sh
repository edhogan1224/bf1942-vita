#!/bin/bash
# make-release.sh [version]: puts what a release is made of into out/release-<version>/: the package as built
# (out/vita/bf_play.vpk), the players' instructions, the licence, the written offer of the source and the list of
# third-party sources. Copies only: it builds nothing and publishes nothing.
set -eu
P=$(cd "$(dirname "$0")/.." && pwd); V=${1:-1.0}; O=$P/out/release-$V
# A test build (join.txt read, or another data folder) is never given out.
if grep -aq "join\.txt\|TEST BUILD" "$P/out/vita/bf_play"; then echo "REFUSED: out/vita/bf_play is a test build"; exit 1; fi
[ "$P/out/vita/bf_play.vpk" -nt "$P/out/vita/bf_play" ] || { echo "REFUSED: bf_play.vpk is older than the program beside it"; exit 1; }
mkdir -p "$O"
cp "$P/out/vita/bf_play.vpk" "$O/Battlefield1942-Vita-$V.vpk"
cp "$P/release/README.txt" "$O/README.txt"
cp "$P/upstream/LICENSE" "$O/LICENSE.txt"
cp "$P/SOURCE-OFFER.md" "$O/SOURCE-OFFER.md"
rm -rf "$O/licenses"; rm -f "$O/THIRD-PARTY.txt"; cp -r "$P/release/licenses" "$O/licenses"
grep -q "FILL IN" "$O/SOURCE-OFFER.md" && echo "NOT READY TO GIVE OUT: SOURCE-OFFER.md has no address for the source yet"
# The commit the source stood at; a release whose package was built from changed files says so.
{ echo "source: https://github.com/edhogan1224/bf1942-vita"; echo "commit: $(git -C "$P" rev-parse HEAD)"
  [ -z "$(git -C "$P" status --porcelain)" ] || echo "NOTE: files were changed after that commit when this folder was made"; } > "$O/SOURCE-COMMIT.txt"
( cd "$O" && sha256sum "Battlefield1942-Vita-$V.vpk" > SHA256.txt && ls -la | cut -c30- )
