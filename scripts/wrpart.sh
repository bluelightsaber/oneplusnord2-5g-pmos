# wrpart.sh PARTNAME IMG SHA256: write IMG to the partition with that GPT name on sdc, verify by read-back
set -e
PN=$1; IMG=$2; WANT=$3
P=; for u in /sys/class/block/sdc*/uevent; do grep -qx "PARTNAME=$PN" $u && P=/dev/$(sed -n 's/^DEVNAME=//p' $u); done
case "$PN" in boot|recovery) ;; *) echo "refusing partition $PN"; exit 1;; esac
[ -n "$P" ] || { echo "no partition $PN"; exit 1; }
[ "$(sha256sum $IMG | cut -d' ' -f1)" = "$WANT" ] || { echo "image sha mismatch: abort"; exit 1; }
S=$(stat -c %s $IMG)
echo "$PN = $P, before: $(head -c $S $P | sha256sum | cut -c1-16)"
dd if=$IMG of=$P bs=1M conv=fsync status=none; sync
got=$(head -c $S $P | sha256sum | cut -d' ' -f1)
echo "read-back $got"; [ "$got" = "$WANT" ] && echo "$PN VERIFIED" || { echo "READ-BACK MISMATCH"; exit 1; }
