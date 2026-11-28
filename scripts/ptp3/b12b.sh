#!/bin/bash
# build #12b = #12 + CONFIG_MTK_DVFSRC=m + CONFIG_REGULATOR_MTK_DVFSRC=m (mainline DVFSRC, MT6893 data, pins the top gear)
N=/srv/nord2-pmos; S=$N/src/linux-wifidbg; O=$N/src/build-netcon
cd $S
cp $O/.config $O/.config.b12
scripts/config --file $O/.config --module MTK_DVFSRC --module REGULATOR_MTK_DVFSRC
export ARCH=arm64 CROSS_COMPILE=/opt/gcc-14.2.0-nolibc/aarch64-linux/bin/aarch64-linux-
make O=$O LOCALVERSION= olddefconfig >/dev/null; grep -E "MTK_DVFSRC|MT6893_MCUPM" $O/.config
make O=$O LOCALVERSION= -j$(nproc) Image Image.gz dtbs modules > $O/build12b.log 2>&1; rc=$?
echo "release $(make -s O=$O LOCALVERSION= kernelrelease) BUILD12b rc=$rc $(date)" >> $O/build12b.log
tail -1 $O/build12b.log; [ $rc = 0 ] || { grep -n "ERROR\|error:" $O/build12b.log | head -20; exit 1; }
ls -l $O/drivers/soc/mediatek/mtk-dvfsrc.ko $O/drivers/regulator/mtk-dvfsrc-regulator.ko $O/drivers/cpufreq/mt6893-mcupm-cpufreq.ko
bash $N/repo/scripts/mk-test-img.sh netcon-b12 netcon initramfs-persist.cpio.gz 2>&1 | tail -1
cd $N/images && python3 ~/mkavbfooter.py test-netcon-b12.img test-netcon-b12-boot.img boot 33554432 && sha256sum test-netcon-b12-boot.img
