#!/bin/sh
# build host: vendor PTP3 ATF config applied + 3 x {urandom8, spin8} unpinned x 10 min
echo "valP start $(date +%T)" >> ~/runs.log
for r in 1 2 3; do for k in urandom spin; do rm -f ~/runone.done; sh ~/runone.sh p3-$k-$r tP$k.sh
  grep -q "PTP3-DONE" ~/hang-p3-$k-$r.log || { echo "valP abort: PTP3 apply failed ($k-$r)" >> ~/runs.log; exit 1; }; done; done
echo "valP done $(date +%T)" >> ~/runs.log
