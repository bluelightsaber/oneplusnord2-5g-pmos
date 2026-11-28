#!/bin/sh
# dmashdl-onegroup.sh (on the phone, as root): LIVE TEST of the TX-hang fix without a kernel change.
# Finding (2026-11-19): soc3_0 DMASHDL maps LMAC queues AC00-02 -> group 0 and AC03 -> group 2; pages charged to
# group 0 come back to group 2 (STATUS_RD_GP0 src count +N, GP2 -N), so group 0's src count creeps up to its max
# quota (0x15d) and the scheduler stops fetching WFDMA1 TX0 = the hang. Map every queue to group 0 so charge and
# refund always hit the same counter. The driver re-programs the default map on every radio power-on, so this
# loop re-applies it (and logs) whenever QUEUE_MAPPING0 is not 0.
M=/proc/net/wlan/mcr
rd() { echo $1 > $M 2>/dev/null && sed -n 's/.*: *\(0x[0-9a-fA-F]*\).*/\1/p' $M; }
while true; do
  if [ -e $M ] && ip link show wlan0 >/dev/null 2>&1; then
    v=$(rd 0x7c0260d0)
    if [ -n "$v" ] && [ "$((v))" -ne 0 ]; then
      for a in 0x7c0260d0 0x7c0260d4 0x7c0260d8 0x7c0260dc; do echo "$a 0x00000000" > $M; done
      logger -t dmashdl-onegroup "queue map was $v -> all queues to group 0 (now $(rd 0x7c0260d0) $(rd 0x7c0260d8))"
    fi
  fi
  sleep 1
done
