#!/bin/bash
# Install and launch a build, capture its screen, fetch its log.
# deploy.sh <vpk name> <title id> <log name on the Vita> [captures] [seconds between them] [seconds to wait before the log]
P=/mnt/d/BF1942-Vita; V() { bash $P/tools/vau.sh "$@" 2>&1; }; C=$P/out/sessions/captures; R=$(date +%H%M%S); N=${1%.vpk}
V system snapshot | grep -o '"foreground":{[^}]*}'
V fs mkdir ux0:data/bf1942 | cut -c1-200
V fs upload --overwrite --yes $P/out/vita/$1 ux0:data/bf1942/$1 | tail -1 | cut -c1-300
V app close $2 | cut -c1-120; sleep 3  # this project's own app, if a run hung
I=$(V app install --yes ux0:data/bf1942/$1 | tail -1 | cut -c1-400); echo "$I"
case "$I" in *'"installed":true'*) ;; *) echo "INSTALL FAILED, not launching"; exit 1;; esac
V app launch $2 | tail -1 | cut -c1-300
for i in $(seq 1 ${4:-4}); do sleep ${5:-15}; V screen capture --output $C/$N-$R-$i.png | tail -1 | cut -c1-250; done
sleep ${6:-0}
V app running | cut -c1-300
V fs download --live ux0:data/bf1942/$3 $C/$N-$R.log | tail -1 | cut -c1-200; cat $C/$N-$R.log
# frames the app saved itself (960x544 RGBA), as PNG
for n in ${7:-}; do
  V fs download ux0:data/bf1942/$n.rgba $P/out/temp/$n.rgba | tail -1 | cut -c1-120
  python3 - $P/out/temp/$n.rgba $C/$N-$R-$n.png <<'PY'
import struct, sys, zlib
d = open(sys.argv[1], 'rb').read(); w, h = 960, 544
rows = b''.join(b'\0' + b''.join(d[(y * w + x) * 4:(y * w + x) * 4 + 3] for x in range(w)) for y in reversed(range(h)))
c = lambda t, b: struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b))
open(sys.argv[2], 'wb').write(b'\x89PNG\r\n\x1a\n' + c(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + c(b'IDAT', zlib.compress(rows)) + c(b'IEND', b''))
PY
done
