#!/bin/sh
# dmashdl-bypass.sh (on the phone, as root): LIVE TEST: run the soc3_0 host TX without the DMA scheduler, as mt76 does
# for the same IP (mt792x_dma.c: clear WFDMA GLO_CFG_EXT0.CSR_TX_DMASHDL_EN, set DMASHDL SW_CONTROL.BYPASS).
# Host MMIO via devmem2: WFDMA1 GLO_CFG_EXT0 = 0x180252b0 (bit 6), DMASHDL SW_CONTROL = 0x18026004 (bit 28).
# Re-applies (and logs) if a radio power-on restores the defaults. Also writes a light monitor CSV.
OUT=${OUT:-/run/wifi-bypass.csv}
dm() { devmem2 $1 w 2>/dev/null | sed -n 's/.*: \(0x[0-9A-Fa-f]*\)$/\1/p'; }
[ -s $OUT ] || echo "time,ext0,swctl,gp0,gp2,tx0_cidx,tx0_didx,tx_pkts" > $OUT
i=0
while true; do
  if ip link show wlan0 >/dev/null 2>&1; then
    e=$(dm 0x180252b0); w=$(dm 0x18026004)
    if [ -n "$e" ] && [ "$((e))" -ne 0 ] && {   # 0 = chip powered down: leave it alone
      [ $((e & 0x40)) -ne 0 ] || [ $((w & 0x10000000)) -eq 0 ]; }; then
      devmem2 0x180252b0 w $(printf 0x%08x $((e & ~0x40))) >/dev/null
      devmem2 0x18026004 w $(printf 0x%08x $((w | 0x10000000))) >/dev/null
      logger -t dmashdl-bypass "ext0 $e swctl $w -> ext0 $(dm 0x180252b0) swctl $(dm 0x18026004)"
    fi
  fi
  i=$((i + 1))
  [ $((i % 5)) -eq 0 ] && echo "$(date +%T),$(dm 0x180252b0),$(dm 0x18026004),$(dm 0x18026140),$(dm 0x18026148),$(dm 0x18025308),$(dm 0x1802530c),$(cat /sys/class/net/wlan0/statistics/tx_packets 2>/dev/null)" >> $OUT
  sleep 2
done
