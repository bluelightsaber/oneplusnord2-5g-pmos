#!/bin/sh
# wifi-shdlmon.sh (on the phone, as root): light DMASHDL monitor through host MMIO (devmem2), no driver round-trips.
# CSV: time, group0/1/2 status (rsv<<16 | src), queue map 0/1, WFDMA1 TX0 cidx/didx, wlan0 tx packets.
INT=${INT:-10}; OUT=${OUT:-/run/wifi-shdlmon.csv}
dm() { devmem2 $1 w 2>/dev/null | sed -n 's/.*: \(0x[0-9A-Fa-f]*\)$/\1/p'; }
[ -s $OUT ] || echo "time,gp0,gp1,gp2,map0,map1,tx0_cidx,tx0_didx,tx_pkts" > $OUT
while true; do
  echo "$(date +%T),$(dm 0x18026140),$(dm 0x18026144),$(dm 0x18026148),$(dm 0x180260d0),$(dm 0x180260d4),$(dm 0x18025308),$(dm 0x1802530c),$(cat /sys/class/net/wlan0/statistics/tx_packets 2>/dev/null)" >> $OUT
  sleep $INT
done
