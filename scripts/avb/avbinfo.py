#!/usr/bin/env python3
# Print the AVB footer + vbmeta (header and descriptors) of a partition image (read-only).
import struct, sys
d = open(sys.argv[1], 'rb').read()
f = d[-64:]
if f[:4] != b'AVBf': print('no footer'); sys.exit(0)
vmaj, vmin, orig, voff, vsz = struct.unpack_from('>IIQQQ', f, 4)
print('footer v%d.%d original_size=0x%x vbmeta_offset=0x%x vbmeta_size=0x%x' % (vmaj, vmin, orig, voff, vsz))
v = d[voff:voff + vsz]
(magic, rmaj, rmin, auth, aux, alg, ho, hs, so, ss, po, ps, pmo, pms, do, ds, rb, flags, rbl) = struct.unpack_from('>4sIIQQIQQQQQQQQQQQII', v, 0)
rel = v[128:176].rstrip(b'\0')
print('vbmeta %s libavb %d.%d auth=%d aux=%d alg=%d pubkey=%d rollback=%d flags=%d rb_loc=%d release=%r' % (magic, rmaj, rmin, auth, aux, alg, ps, rb, flags, rbl, rel))
p = 256 + auth + do; end = p + ds
while p < end:
    tag, nb = struct.unpack_from('>QQ', v, p)
    if tag == 2:
        isz, = struct.unpack_from('>Q', v, p + 16); halg = v[p + 24:p + 56].rstrip(b'\0')
        nl, sl, dl, fl = struct.unpack_from('>IIII', v, p + 56); o = p + 56 + 16 + 60
        print('  HASH name=%r image_size=0x%x alg=%r salt_len=%d digest_len=%d flags=%d' % (v[o:o + nl], isz, halg, sl, dl, fl))
    elif tag == 0:
        kl, vl = struct.unpack_from('>QQ', v, p + 16); o = p + 32
        print('  PROP %r=%r' % (v[o:o + kl], v[o + kl + 1:o + kl + 1 + vl]))
    else: print('  tag', tag, nb)
    p += 16 + nb
