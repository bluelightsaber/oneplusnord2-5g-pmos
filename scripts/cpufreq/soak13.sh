#!/bin/sh
# Server-like soak for the production candidate (#13: MCUPM cpufreq + EEM + LVTS throttling, all autoloaded,
# battery guard active). Every 120 s: N = 0..6 spin workers for 30 s, then 90 s idle; every 4th cycle also
# 1 GiB write + sync + read-back + checksum on /data. Logs every 10 s. Guards: battery > 45 C -> no CPU load;
# capacity < 25 % -> stop. The battery guard (charge-limit) owns scaling_max_freq.
DUR=${DUR:-21600}
case "$(uname -r)" in 7.3.3-netcon) ;; *) echo "not the test kernel"; echo END-ABORT; exit 1;; esac
[ -d /sys/devices/system/cpu/cpufreq/policy7 ] || { echo "cpufreq not up"; echo END-ABORT; exit 1; }
B=/sys/class/power_supply/bq28z610-0
lv(){ m=-999; for f in $(grep -l "$1" /sys/class/thermal/thermal_zone*/type); do t=$(cat ${f%type}temp); t=$((t/1000)); [ $t -gt $m ] && m=$t; done; echo $m; }
bt(){ cat /sys/class/thermal/thermal_zone0/temp; }
fq(){ for p in 0 4 7; do printf "%s/" $(( $(cat /sys/devices/system/cpu/cpufreq/policy$p/scaling_cur_freq) / 1000 )); done; }
mx(){ for p in 0 4 7; do printf "%s/" $(( $(cat /sys/devices/system/cpu/cpufreq/policy$p/scaling_max_freq) / 1000 )); done; }
st(){ echo "$(date +%T) up=$(cut -d' ' -f1 /proc/uptime) n=$1 f=$(fq) cap=$(mx) big=$(lv cpu-b) lit=$(lv cpu-l) bat=$(bt) soc=$(cat $B/capacity) ibat=$(cat $B/current_now) load=$(cut -d' ' -f1 /proc/loadavg)"; }
uname -rv; echo "SOAK13 start $(date +%T) dur=$DUR"
end=$(( $(date +%s) + DUR )); cyc=0
while [ $(date +%s) -lt $end ]; do
  cyc=$((cyc+1)); n=$(( $(od -An -N1 -tu1 /dev/urandom) % 7 ))
  [ $(bt) -gt 45000 ] && n=0
  [ $(cat $B/capacity) -lt 25 ] && { echo "STOP capacity<25"; break; }
  for i in $(seq $n); do timeout 30 sh -c 'while :; do :; done' & done
  if [ $((cyc % 4)) = 0 ]; then
    ( t0=$(date +%s); dd if=/dev/urandom of=/data/soak.bin bs=1M count=1024 status=none && sync && a=$(md5sum < /data/soak.bin) \
      && echo 3 > /proc/sys/vm/drop_caches && b=$(md5sum < /data/soak.bin); rm -f /data/soak.bin
      [ "$a" = "$b" ] && echo "$(date +%T) IO ok $(( $(date +%s) - t0 )) s" || echo "$(date +%T) IO MISMATCH" ) &
  fi
  for k in 1 2 3; do sleep 10; st $n; done
  wait
  for k in 1 2 3 4 5 6 7 8 9; do sleep 10; st 0; done
done
echo "SOAK13 end $(date +%T) cycles=$cyc"; echo END
