#!/usr/bin/env python3
# Append an unsigned (algorithm NONE) AVB hash footer to a boot image, like
# `avbtool add_hash_footer --partition_name NAME --partition_size SIZE` without a key.
# Usage: mkavbfooter.py IN OUT NAME PARTITION_SIZE
import hashlib, os, struct, sys
src, dst, name, psize = sys.argv[1], sys.argv[2], sys.argv[3].encode(), int(sys.argv[4], 0)
img = open(src, 'rb').read(); orig = len(img)
salt = os.urandom(32); digest = hashlib.sha256(salt + img).digest()
def pad8(b): return b + b'\0' * (-len(b) % 8)
# hash descriptor (tag 2)
body = struct.pack('>Q32sIIII60s', orig, b'sha256', len(name), len(salt), len(digest), 0, b'') + name + salt + digest
body = pad8(body); desc = struct.pack('>QQ', 2, len(body)) + body
aux = desc + b'\0' * (-len(desc) % 64)
hdr = struct.pack('>4sIIQQIQQQQQQQQQQQII48s80s', b'AVB0', 1, 0, 0, len(aux), 0,
                  0, 0, 0, 0, 0, 0, 0, 0, 0, len(desc), 0, 0, 0, b'pmos mkavbfooter', b'')
assert len(hdr) == 256
vbmeta = hdr + aux
voff = (orig + 4095) // 4096 * 4096
footer = struct.pack('>4sIIQQQ28s', b'AVBf', 1, 0, orig, voff, len(vbmeta), b'')
assert len(footer) == 64 and voff + len(vbmeta) <= psize - 64
out = bytearray(psize); out[:orig] = img; out[voff:voff + len(vbmeta)] = vbmeta; out[-64:] = footer
open(dst, 'wb').write(out)
print('orig=0x%x vbmeta_offset=0x%x vbmeta_size=0x%x digest=%s' % (orig, voff, len(vbmeta), digest.hex()))
