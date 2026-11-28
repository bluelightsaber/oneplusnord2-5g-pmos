set -- urandom
abort(){ echo END-ABORT; exit 1; }
# Apply the vendor PTP3 (CINST/CTT/PDP/DT/IGLRE) ATF configuration, then run the 8-worker load test.
rmmod denniz_ptp3 2>/dev/null; insmod /var/tmp/denniz_ptp3.ko mode=1 || abort
dmesg | tail -60 | grep -E "after|applied"
dmesg | tail -60 | grep -q "after cinst cpu7 ls_en=f0" || { echo "PTP3 not applied"; abort; }
echo PTP3-DONE
K=${1:-spin}; B=/sys/class/power_supply/bq28z610-0
lv(){ m=-999; for f in $(grep -l "$1" /sys/class/thermal/thermal_zone*/type); do t=$(cat ${f%type}temp); t=$((t/1000)); [ $t -gt $m ] && m=$t; done; echo $m; }
bt(){ cat /sys/class/thermal/thermal_zone0/temp; }
c7(){ awk '/^cpu7 /{print $5+$6, $2+$3+$4+$5+$6+$7+$8}' /proc/stat; }
uname -v; echo "isolated=$(cat /sys/devices/system/cpu/isolated)"
echo "STEP $K wait-cool $(date +%T) bat=$(bt)"; while [ $(bt) -gt 36000 ]; do sleep 10; done
echo "STEP $K start $(date +%T)"
for i in 1 2 3 4 5 6 7 8; do
  if [ $K = spin ]; then timeout 600 sh -c 'while :; do :; done' &
  else timeout 600 tail -c 1048576 /dev/urandom >/dev/null 2>&1 & fi
done
end=$(( $(date +%s) + 600 )); set -- $(c7); pi=$1; pt=$2
while [ $(date +%s) -lt $end ]; do
  sleep 1; set -- $(c7); di=$(( $1 - pi )); dt=$(( $2 - pt )); pi=$1; pt=$2; [ $dt -gt 0 ] || dt=1
  echo "$(date +%T) s=$K up=$(cut -d' ' -f1 /proc/uptime) big=$(lv cpu-b) lit=$(lv cpu-l) bat=$(bt) ibat=$(cat $B/current_now) load=$(cut -d' ' -f1 /proc/loadavg) cpu7idle=$(( 100 * di / dt ))%"
  [ $(bt) -gt 45000 ] && { echo "ABORT battery>45C $(date +%T)"; break; }; [ $(lv cpu-b) -gt 95 ] && { echo "ABORT cpu>95C $(date +%T)"; break; }
done
kill $(jobs -p) 2>/dev/null; pkill -x tail; sleep 3
echo END
