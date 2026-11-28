#!/bin/bash
# build-wifidbg.sh (build host): build the Wi-Fi debug/fix kernel from the worktree src/linux-wifidbg (branch wifidbg,
# based on the production commit) into src/build-wifidbg, keeping the production release string
# (CONFIG_LOCALVERSION="-g<prod hash>", LOCALVERSION_AUTO off, LOCALVERSION= on the make line) so the installed
# modules still load. Kernel only (Image + Image.gz); for kexec tests. Log: build-wifidbg/build.log
set -u
N=/srv/nord2-pmos; SRC=$N/src/linux-wifidbg; O=$N/src/build-wifidbg
export ARCH=arm64 CROSS_COMPILE=/opt/gcc-14.2.0-nolibc/aarch64-linux/bin/aarch64-linux-
renice -n ${NICE:-10} -p $$ >/dev/null
cd $SRC || exit 1
make O=$O LOCALVERSION= -j${JOBS:-$(nproc)} Image Image.gz > $O/build.log 2>&1; rc=$?
echo "release $(make -s O=$O LOCALVERSION= kernelrelease) BUILD rc=$rc $(date)" >> $O/build.log; tail -4 $O/build.log; exit $rc
