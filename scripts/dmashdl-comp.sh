#!/bin/sh
# dmashdl-comp: compensate the DMASHDL group 0 / group 2 accounting drift on denniz (gen4m, soc3_0).
# Pages charged to group 0 (AC0-2) are partly refunded to group 2 (AC3): GP0 SRC_CNT drifts up by d and
# GP2 SRC_CNT drifts down (negative, 12-bit) by the same d. Once GP0 reaches its max quota (0x15d) the
# scheduler stops fetching WFDMA1 TX0 -> Wi-Fi TX hang. Raise the group 0 max quota by d so the real
# usage limit stays 0x15d. Registers: GROUP0_CONTROL 0x18026020 (max [27:16], min [11:0]),
# STATUS_RD_GP2 0x18026148 (SRC_CNT [11:0]).
OUT=${OUT:-/run/wifi-comp.csv}
BASE=${BASE:-0x15d}
dm() { devmem2 $1 w 2>/dev/null | sed -n 's/.*: \(0x[0-9A-Fa-f]*\)$/\1/p'; }
[ -s $OUT ] || echo "time,g0ctl,gp0,gp2,d,tx0_cidx,tx0_didx,tx_pkts" > $OUT
i=0
while true; do
  if ip link show wlan0 >/dev/null 2>&1; then
    c=$(dm 0x18026020); g2=$(dm 0x18026148)
    if [ -n "$c" ] && [ "$((c))" -ne 0 ]; then       # 0 = chip powered down: leave it alone
      s=$((g2 & 0xfff)); d=0
      [ $s -ge 2048 ] && d=$((4096 - s))
      m=$((BASE + d)); [ $m -gt 4095 ] && m=4095
      want=$(( (c & ~0x0fff0000) | (m << 16) ))
      if [ $want -ne $((c)) ]; then
        devmem2 0x18026020 w $(printf 0x%08x $want) >/dev/null
        [ $(( (c >> 16) & 0xfff )) -eq $((BASE)) ] || [ $((i % 30)) -eq 0 ] && \
          logger -t dmashdl-comp "g0ctl $c -> $(printf 0x%08x $want) (gp2 $g2, d $d)"
      fi
    fi
  fi
  i=$((i + 1))
  [ $((i % 5)) -eq 0 ] && echo "$(date +%T),$(dm 0x18026020),$(dm 0x18026140),$(dm 0x18026148),$d,$(dm 0x18025308),$(dm 0x1802530c),$(cat /sys/class/net/wlan0/statistics/tx_packets 2>/dev/null)" >> $OUT
  sleep 1
done
