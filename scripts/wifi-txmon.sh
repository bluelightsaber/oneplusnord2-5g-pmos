#!/bin/sh
# wifi-txmon.sh (on the phone, as root): sample the gen4m/soc3_0 TX resources every INT s into a CSV, to see what
# runs out before the WFDMA1 TX0 hang (plan: telefono/PLAN-wifi-txhang.md, phase A). Read-only.
# Chip registers through the driver's /proc/net/wlan/mcr (bus mapping done by the driver), host WFDMA via devmem2.
INT=${INT:-5}; OUT=${OUT:-/run/wifi-txmon.csv}; M=/proc/net/wlan/mcr
mcr() { echo $1 > $M 2>/dev/null && sed -n 's/.*: *\(0x[0-9a-fA-F]*\).*/\1/p' $M; }
dm() { devmem2 $1 w 2>/dev/null | sed -n 's/.*: \(0x[0-9A-Fa-f]*\)$/\1/p'; }
R="0x820c0100 0x820c0114 0x820c00b0 0x820c0400 0x820c8100 0x820c8110 0x820c8114 0x820c80b0 0x7c026100 0x7c026140 0x7c026144 0x7c026148 0x7c02614c"
[ -s $OUT ] || echo "time,ple_free,ple_hifpg,ple_qempty,ple_pause0,pse_free,pse_hif0grp,pse_hifpg,pse_qempty,shdl_rd,shdl_gp0,shdl_gp1,shdl_gp2,shdl_gp3,tx0_cidx,tx0_didx,tx17_cidx,tx17_didx,tx_pkts,tx_bytes,txtimeout" > $OUT
while true; do
  l=$(date +%T)
  if [ -e $M ] && ip link show wlan0 >/dev/null 2>&1; then
    for r in $R; do l="$l,$(mcr $r)"; done
  else for r in $R; do l="$l,"; done; fi
  l="$l,$(dm 0x18025308),$(dm 0x1802530c),$(dm 0x18025418),$(dm 0x1802541c)"
  l="$l,$(cat /sys/class/net/wlan0/statistics/tx_packets 2>/dev/null),$(cat /sys/class/net/wlan0/statistics/tx_bytes 2>/dev/null)"
  l="$l,$(dmesg | grep -c 'Tx timeout')"
  echo "$l" >> $OUT
  sleep $INT
done
