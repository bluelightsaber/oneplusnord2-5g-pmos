#!/bin/sh
# charge-limit: battery guard for the denniz headless server.
#
# 1. Charge window: keep the battery between LOW and HIGH % (default 45..65) by toggling ONLY the MP2650
#    charge-enable bit (0x5c reg 0x08 bit 4, read-modify-write via i2cset -m). A charge phase starts at
#    <= LOW and ends at >= HIGH. The charger watchdog is off on denniz, so the bit stays as written.
# 2. Temperature: charging is paused at battery temp >= TCUT and resumed (inside the same charge phase)
#    at <= TRESUME (tenths of °C, gauge reading).
# 3. CPU power cap: when the battery needs charge but is too warm to take it (or drains although charging
#    is on), the CPUs are capped harder, step by step, so the phone cools down and charging can resume.
#    Caps are lifted slowly once everything is cool. A low battery forces a minimum cap level.
#    Levels 0..MAXLVL; level k caps each cpufreq policy to its (2k)-th fastest OPP (MAXLVL = slowest).
#    No cpufreq (kernel without the MCUPM driver): the cap part is skipped.
#
# Fail-safe: on stop/error charging is re-enabled and the CPU caps are removed.
LOW=${LOW:-45}; HIGH=${HIGH:-65}; TCUT=${TCUT:-${MAXTEMP:-450}}; TRESUME=${TRESUME:-430}
TWARM=${TWARM:-420}; TCOOL=${TCOOL:-400}; THOT=${THOT:-470}
CAP_LOW=${CAP_LOW:-30}; CAP_CRIT=${CAP_CRIT:-15}; MAXLVL=7
PERIOD=${PERIOD:-10}; UP_FAST=${UP_FAST:-20}; UP_SLOW=${UP_SLOW:-60}; DOWN=${DOWN:-120}
P=/sys/class/power_supply/bq28z610-0
CF=/sys/devices/system/cpu/cpufreq
B=$(for d in /sys/bus/i2c/devices/i2c-*; do readlink -f $d/device 2>/dev/null | grep -q 1101a000 && basename $d; done | sed "s/i2c-//" | head -1)
log() { echo "charge-limit: $*"; }
[ -n "$B" ] && [ -d $P ] || { log "no charger bus or gauge"; exit 1; }
chg() { i2cset -y -m 0x10 $B 0x5c 0x08 $1 b; }          # $1 = 0x10 enable, 0x00 disable
en() { echo $(( ($(i2cget -y $B 0x5c 0x08 b) >> 4) & 1 )); }

# CPU cap: level -> scaling_max_freq of every policy
setcap() {
  for p in $CF/policy*; do
    [ -r $p/scaling_available_frequencies ] || continue
    set -- $(tr ' ' '\n' < $p/scaling_available_frequencies | grep . | sort -rn)
    n=$#; k=$(( 2 * lvl + 1 )); [ $lvl -ge $MAXLVL ] && k=$n; [ $k -gt $n ] && k=$n
    eval f=\${$k}
    [ $lvl = 0 ] && f=$(cat $p/cpuinfo_max_freq)
    echo $f > $p/scaling_max_freq 2>/dev/null
  done
}
caps() { for p in $CF/policy*; do [ -r $p/scaling_max_freq ] && printf "%s " $(( $(cat $p/scaling_max_freq) / 1000 )); done; }

cleanup() { trap - TERM INT EXIT; chg 0x10; lvl=0; setcap; log "stopped: charging re-enabled, CPU caps removed"; exit 0; }
trap cleanup TERM INT EXIT

c=$(cat $P/capacity); phase=0; [ "$c" -lt "$HIGH" ] && [ "$(en)" = 1 ] && phase=1
lvl=0; setcap; tl=0; drain=0
log "start: keep $LOW..$HIGH %, charge cut ${TCUT}/resume ${TRESUME}, warm $TWARM, cool $TCOOL, bus i2c-$B, CHG_EN=$(en), phase=$phase"
while :; do
  c=$(cat $P/capacity); t=$(cat $P/temp); i=$(cat $P/current_now); e=$(en); now=$(cut -d. -f1 /proc/uptime)
  # charge phase and charge enable
  [ "$c" -le "$LOW" ] && phase=1
  [ "$c" -ge "$HIGH" ] && phase=0
  if [ $phase = 0 ]; then w=0; why="cap $c%, outside charge phase"
  elif [ "$t" -ge "$TCUT" ]; then w=0; why="battery $t >= $TCUT"
  elif [ "$e" = 0 ] && [ "$t" -gt "$TRESUME" ]; then w=0; why="battery $t, waiting for <= $TRESUME"
  else w=1; why="cap $c%, battery $t"; fi
  if [ "$w" != "$e" ]; then
    if [ "$w" = 1 ]; then chg 0x10; else chg 0x00; fi
    log "CHG_EN $e -> $w ($why), $(cat $P/voltage_now) uV, $i uA"
  fi
  # CPU cap level
  if [ $phase = 1 ] && [ "$w" = 1 ] && [ "$i" -lt 0 ]; then drain=$((drain + 1)); else drain=0; fi
  new=$lvl; step=0
  if [ $phase = 1 ] && [ "$t" -ge "$TRESUME" ] && [ "$w" = 0 ]; then step=$UP_FAST; why="charging blocked by temperature ($t)"
  elif [ "$t" -ge "$THOT" ]; then step=$UP_FAST; why="battery hot ($t)"
  elif [ $phase = 1 ] && [ "$t" -ge "$TWARM" ]; then step=$UP_SLOW; why="battery warm while charging ($t)"
  elif [ $drain -ge 3 ]; then step=$UP_SLOW; why="draining while charging ($i uA)"
  fi
  if [ $step -gt 0 ]; then
    [ $((now - tl)) -ge $step ] && [ $lvl -lt $MAXLVL ] && new=$((lvl + 1))
  elif [ $lvl -gt 0 ] && [ "$t" -le "$TCOOL" ] && [ $((now - tl)) -ge $DOWN ]; then new=$((lvl - 1)); why="cool ($t)"
  fi
  floor=0; [ "$c" -le "$CAP_LOW" ] && floor=3; [ "$c" -le "$CAP_CRIT" ] && floor=$MAXLVL
  [ $new -lt $floor ] && { new=$floor; why="battery low ($c%)"; }
  if [ $new != $lvl ]; then
    lvl=$new; tl=$now; setcap
    [ -d $CF/policy0 ] && log "CPU cap level $lvl ($why): max MHz $(caps)"
  fi
  sleep $PERIOD
done
