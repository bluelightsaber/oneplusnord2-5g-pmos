#!/bin/bash
# build #12c = #12b + faster CPU thermal reaction: passive trip 75 C, polling 250 ms / 100 ms passive on the 8 CPU zones
N=/srv/nord2-pmos; S=$N/src/linux-wifidbg; O=$N/src/build-netcon; F=arch/arm64/boot/dts/mediatek/mt6893-lvts.dtsi
cd $S
[ "$(git log -1 --format=%h)" = 7d6c147f7 ] || { echo "unexpected HEAD"; exit 1; }
python3 - $F <<'PY'
import sys, re
p = sys.argv[1]; s = open(p).read(); out = []; zone = False; n = 0
for line in s.split("\n"):
    if re.match(r"\t\tcpu-[bl]\d-thermal \{$", line): zone = True
    if zone and line == "\t\t\tpolling-delay = <1000>;": line = "\t\t\tpolling-delay = <250>;"; n += 1
    if zone and line == "\t\t\tpolling-delay-passive = <250>;": line = "\t\t\tpolling-delay-passive = <100>;"; n += 1
    if zone and line == "\t\t\t\t\ttemperature = <85000>;": line = "\t\t\t\t\ttemperature = <75000>;"; n += 1
    if line == "\t\t};": zone = False
    out.append(line)
assert n == 24, n
s = "\n".join(out).replace("(passive trip at 85 C)", "(passive trip at 75 C, 100 ms passive polling)")
open(p, "w").write(s); print("dts ok")
PY
git commit -q -am "arm64: dts: mediatek: mt6893-lvts: throttle CPUs earlier and poll faster

At full speed the A78 hot spot rises ~50 C within one second; with an 85 C trip and 1 s / 250 ms polling
step_wise reacted after the zone was already above 100 C. Trip at 75 C, poll every 250 ms (100 ms while
throttling), like the vendor kernel that bounces the big cores within seconds under all-core load.

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
git log --oneline -1
export ARCH=arm64 CROSS_COMPILE=/opt/gcc-14.2.0-nolibc/aarch64-linux/bin/aarch64-linux-
make O=$O LOCALVERSION= -j$(nproc) Image Image.gz dtbs modules > $O/build12c.log 2>&1; rc=$?
echo "BUILD12c rc=$rc $(date)" >> $O/build12c.log; tail -1 $O/build12c.log; [ $rc = 0 ] || { grep -n "ERROR\|error:" $O/build12c.log | head; exit 1; }
bash $N/repo/scripts/mk-test-img.sh netcon-b12 netcon initramfs-persist.cpio.gz 2>&1 | tail -1
cd $N/images && python3 ~/mkavbfooter.py test-netcon-b12.img test-netcon-b12-boot.img boot 33554432 && sha256sum test-netcon-b12-boot.img
