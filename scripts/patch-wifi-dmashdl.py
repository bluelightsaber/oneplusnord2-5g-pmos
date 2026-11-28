#!/usr/bin/env python3
"""gen4m (CONNAC2 soc3_0): keep each WMM set's AC3 queue in the set's DMASHDL group (fixes the "TX hang").

Observed on denniz (MT6893), 2026-11-19: the MTK default queue map puts LMAC AC00-02 in group 0 but AC03 in group 2
(and AC10-12 in group 1, AC13 in group 2). Some frames are charged to group 0 when the host DMA fetches them but
their pages are returned as AC03, i.e. to group 2: STATUS_RD_GP0's source count goes +N while GP2's goes -N. Group 0
only grows; when it reaches its max quota (0x15d pages) the DMA scheduler stops fetching the WFDMA1 TX0 data ring
(ring full, DMA idle, gateway unreachable) until the radio is power-cycled, which resets the counters. It drifts
fastest around (re)connections: hangs after 4-20 min of traffic, or a few minutes after boot.
Mapping AC3 into the same group as AC0-2 of its set keeps charge and refund in one counter. Moving EVERY queue
(incl. ALTX/BMC/BCN/HW-reserved) into group 0 was tried and caused other TX stalls, so only AC3 moves.
Idempotent. Usage: patch-wifi-dmashdl.py <kernel tree>
"""
import re, sys, pathlib

K = pathlib.Path(sys.argv[1])
f = K / "drivers/misc/mediatek/connectivity/wlan_drv_gen4m/include/chips/hal_dmashdl_soc3_0.h"
s = f.read_text()
MARK = "denniz: AC3 in its WMM set's DMASHDL group"
if MARK in s:
    print("already patched")
    sys.exit(0)
NEW = {3: 0, 7: 1, 11: 0, 15: 1}
for q, g in NEW.items():
    pat = re.compile(r"(#define MT6885_DMASHDL_QUEUE_%d_TO_GROUP\s+)\(0x[0-9A-Fa-f]+\)" % q)
    s, n = pat.subn(lambda m: m.group(1) + "(0x%x)" % g, s)
    assert n == 1, f"queue {q} define not found"
anchor = "#define MT6885_DMASHDL_QUEUE_0_TO_GROUP"
assert s.count(anchor) == 1
s = s.replace(anchor, "/* " + MARK + " (was group 2): pages charged to\n"
              " * group 0 came back to group 2 until group 0 hit its max quota and TX stalled.\n */\n" + anchor)
f.write_text(s)
print("patched", f)
