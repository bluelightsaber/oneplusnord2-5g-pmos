#!/bin/sh
# Thermal throttling test: performance governor, 8 spin workers, log freq/temps; safety abort at 100 C / battery 45 C.
case "$(uname -r)" in 7.3.3-netcon) ;; *) echo "not the test kernel"; exit 1;; esac
lsmod | grep -q mt6893_mcupm_cpufreq || { echo "cpufreq driver not loaded"; exit 1; }
lv(){ m=-999; for f in $(grep -l "$1" /sys/class/thermal/thermal_zone*/type); do t=$(cat ${f%type}temp); t=$((t/1000)); [ $t -gt $m ] && m=$t; done; echo $m; }
f(){ echo $(( $(cat /sys/devices/system/cpu/cpufreq/policy$1/scaling_cur_freq) / 1000 )); }
cs(){ cat /sys/class/thermal/cooling_device$1/cur_state; }
[ $(cat /sys/class/power_supply/bq28z610-0/capacity) -lt 50 ] && { echo "ABORT battery below 50 %"; exit 1; }
set -- ${MAXF:-2000000 2600000 3000000}; i=1
for p in 0 4 7; do eval m=\${$i}; echo $m > /sys/devices/system/cpu/cpufreq/policy$p/scaling_max_freq; i=$((i+1))
  echo performance > /sys/devices/system/cpu/cpufreq/policy$p/scaling_governor; done
echo "caps: $(cat /sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq) $(cat /sys/devices/system/cpu/cpufreq/policy4/scaling_max_freq) $(cat /sys/devices/system/cpu/cpufreq/policy7/scaling_max_freq)"
echo "start $(date +%T) big=$(lv cpu-b) lit=$(lv cpu-l)"
for i in 1 2 3 4 5 6 7 8; do timeout ${DUR:-360} sh -c 'while :; do :; done' & done
end=$(( $(date +%s) + ${DUR:-360} ))
while [ $(date +%s) -lt $end ]; do
  sleep 1; b=$(lv cpu-b); l=$(lv cpu-l); bt=$(cat /sys/class/thermal/thermal_zone0/temp)
  echo "$(date +%T) s=thr big=$b lit=$l bat=$bt f=$(f 0)/$(f 4)/$(f 7) cdev=$(cs 0)/$(cs 1)/$(cs 2) v=$(for r in /sys/class/regulator/regulator.*; do n=$(cat $r/name); case $n in 6_vbuck1|7_vbuck3) printf '%s,' $(cat $r/microvolts);; esac; done)"
  { [ $(cat /sys/class/power_supply/bq28z610-0/capacity) -lt 50 ] || [ $b -gt ${TMAX:-100} ] || [ $l -gt ${TMAX:-100} ] || [ $bt -gt 45000 ]; } && { echo "ABORT temp $(date +%T)"; break; }
done
kill $(jobs -p) 2>/dev/null; sleep 2
for p in 0 4 7; do echo schedutil > /sys/devices/system/cpu/cpufreq/policy$p/scaling_governor; done
echo END
