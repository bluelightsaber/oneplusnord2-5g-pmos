#!/bin/bash
# build #12 = #11 + MT6893 MCUPM cpufreq driver (=m) + LVTS passive trips with CPU cooling maps
N=/srv/nord2-pmos; S=$N/src/linux-wifidbg; O=$N/src/build-netcon
cd $S
[ "$(git log -1 --format=%h)" = 2c18df50e ] || { echo "unexpected HEAD"; exit 1; }
[ -z "$(git status --porcelain --untracked-files=no)" ] || { echo "dirty tree"; exit 1; }
python3 ~/b12-edit.py $S ~/mt6893-mcupm-cpufreq.c || exit 1
git add drivers/cpufreq/mt6893-mcupm-cpufreq.c
git commit -q -am "cpufreq: add an MT6893 MCUPM CPU DVFS driver; dts: CPU cooling for LVTS zones

The MT6893 CPU PLLs and Vproc/Vsram rails are owned by the MCUPM coprocessor firmware. The new driver
replays the vendor kernel's bring-up (debug repo guards, FY_30G26G/CCI_30G26G OPP tables in CSRAM,
IPI_DVFS_INIT_PTBL, IPI_INIT_VOLT_SETTING per cluster, IPI_DVFS_INIT level 1) and then requests
frequencies by writing an OPP index per cluster into CSRAM, as mtk_cpufreq_hybrid.c does. It is a
cooling device; the LVTS CPU zones get a passive trip at 85 C mapped to the LL, L and B policies.

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
git log --oneline -1
cp $O/.config $O/.config.b11
scripts/config --file $O/.config --module ARM_MT6893_MCUPM_CPUFREQ
export ARCH=arm64 CROSS_COMPILE=/opt/gcc-14.2.0-nolibc/aarch64-linux/bin/aarch64-linux-
make O=$O LOCALVERSION= olddefconfig >/dev/null; grep MCUPM_CPUFREQ $O/.config
make O=$O LOCALVERSION= -j$(nproc) Image Image.gz dtbs modules > $O/build12.log 2>&1; rc=$?
echo "release $(make -s O=$O LOCALVERSION= kernelrelease) BUILD12 rc=$rc $(date)" >> $O/build12.log
tail -1 $O/build12.log; [ $rc = 0 ] || { grep -n "ERROR\|error:\|warning: .*mcupm" $O/build12.log | head -20; exit 1; }
grep -n "mt6893-mcupm-cpufreq.c" $O/build12.log | head
ls -l $O/drivers/cpufreq/mt6893-mcupm-cpufreq.ko; grep -c "mt6893-mcupm-cpufreq" $O/arch/arm64/boot/Image
bash $N/repo/scripts/mk-test-img.sh netcon-b12 netcon initramfs-persist.cpio.gz 2>&1 | tail -1
cd $N/images && python3 ~/mkavbfooter.py test-netcon-b12.img test-netcon-b12-boot.img boot 33554432 && sha256sum test-netcon-b12-boot.img
