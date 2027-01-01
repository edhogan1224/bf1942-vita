#!/bin/bash
# Install and launch the probe, capture its screen, fetch its log.
P=/mnt/d/BF1942-Vita; V() { bash $P/tools/vau.sh "$@" 2>&1; }; C=$P/out/sessions/captures; R=$(date +%H%M%S)
V system snapshot | grep -o '"foreground":{[^}]*}'
V fs mkdir ux0:data/bf1942 | cut -c1-200
V fs upload --overwrite --yes $P/out/vita/bf_probe.vpk ux0:data/bf1942/bf_probe.vpk | tail -1 | cut -c1-300
V app install --yes ux0:data/bf1942/bf_probe.vpk | tail -1 | cut -c1-400
V app launch BFVP00001 | tail -1 | cut -c1-300
for i in 1 2 3 4; do sleep 15; V screen capture --output $C/probe-$R-$i.png | tail -1 | cut -c1-250; done
V app running | cut -c1-300
V fs download --live ux0:data/bf1942/probe.log $C/probe-$R.log | tail -1 | cut -c1-200; cat $C/probe-$R.log
