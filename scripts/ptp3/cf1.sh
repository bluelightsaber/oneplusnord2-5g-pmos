#!/bin/sh
# Load the MCUPM cpufreq driver on test kernel #12b and report policies.
case "$(uname -r)" in 7.3.3-netcon) ;; *) echo "not the test kernel"; exit 1;; esac
modprobe spmi-mtk-pmif; modprobe mt6315-regulator; sleep 2
modprobe mt6893-mcupm-cpufreq; sleep 2
dmesg | grep -i -E "mcupm|cpufreq" | tail -8
for p in /sys/devices/system/cpu/cpufreq/policy*; do
  echo "$(basename $p): cpus=$(cat $p/related_cpus) gov=$(cat $p/scaling_governor) cur=$(cat $p/scaling_cur_freq) min=$(cat $p/scaling_min_freq) max=$(cat $p/scaling_max_freq)"
  echo "   avail: $(cat $p/scaling_available_frequencies)"
done
ls /sys/class/thermal | grep -c cooling_device; for c in /sys/class/thermal/cooling_device*; do echo "$(basename $c) $(cat $c/type) max_state=$(cat $c/max_state) cur=$(cat $c/cur_state)"; done
for r in /sys/class/regulator/regulator.*; do n=$(cat $r/name); case $n in 6_vbuck1|7_vbuck3|vsram_proc1|vsram_proc2) printf "%s=%s " $n $(cat $r/microvolts);; esac; done; echo
