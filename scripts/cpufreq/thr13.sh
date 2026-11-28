#!/bin/sh
# Guarded 8-core stress for 180 s: log big/little temps, cooling states, freqs; stop if battery > 45 C.
T=/sys/class/thermal; P=/sys/class/power_supply/bq28z610-0
zt() { m=0; for z in $T/thermal_zone*; do case $(cat $z/type) in $1*) v=$(cat $z/temp); [ $v -gt $m ] && m=$v;; esac; done; echo $((m/1000)); }
pids=; for i in 0 1 2 3 4 5 6 7; do taskset -c $i sh -c 'while :; do :; done' & pids="$pids $!"; done
mx=0
for s in $(seq 36); do
  b=$(zt cpu-b); l=$(zt cpu-l); bt=$(cat $P/temp); [ $b -gt $mx ] && mx=$b
  cd=$(for c in $T/cooling_device[012]; do printf "%s/" $(cat $c/cur_state); done)
  f=$(for p in /sys/devices/system/cpu/cpufreq/policy*; do printf "%s/" $(($(cat $p/scaling_cur_freq)/1000)); done)
  echo "t=$((s*5)) big=$b lit=$l bat=$bt cool=$cd f=$f"
  [ $bt -gt 450 ] && { echo "battery hot: stop"; break; }
  sleep 5
done
kill $pids; echo "max big $mx"
dmesg | grep "EEM.*offset" | tail -12
