#!/usr/bin/env python3
"""Build #12 tree edits: MCUPM cpufreq driver (Kconfig/Makefile), DT node, CPU cooling cells, passive trips."""
import re, sys, pathlib
root = pathlib.Path(sys.argv[1]); drv = pathlib.Path(sys.argv[2])
def edit(p, f):
    p = root / p; s = p.read_text(); t = f(s)
    assert t != s, p; p.write_text(t)
(root / "drivers/cpufreq/mt6893-mcupm-cpufreq.c").write_text(drv.read_text())
edit("drivers/cpufreq/Kconfig.arm", lambda s: s.replace("config ARM_MEDIATEK_CPUFREQ_HW\n", """config ARM_MT6893_MCUPM_CPUFREQ
	tristate "MediaTek MT6893 MCUPM CPU DVFS"
	depends on ARCH_MEDIATEK || COMPILE_TEST
	depends on REGULATOR
	help
	  CPU frequency scaling on MT6893 (Dimensity 1100/1200) through the
	  MCUPM coprocessor firmware, which owns the CPU PLLs and rails.

config ARM_MEDIATEK_CPUFREQ_HW
""", 1))
edit("drivers/cpufreq/Makefile", lambda s: s.replace("obj-$(CONFIG_ARM_MEDIATEK_CPUFREQ_HW)", "obj-$(CONFIG_ARM_MT6893_MCUPM_CPUFREQ)\t+= mt6893-mcupm-cpufreq.o\nobj-$(CONFIG_ARM_MEDIATEK_CPUFREQ_HW)", 1))

def lvts(s):
    s = s.replace("#include <dt-bindings/clock/mediatek,mt6893-clk.h>\n",
                  "#include <dt-bindings/clock/mediatek,mt6893-clk.h>\n#include <dt-bindings/thermal/thermal.h>\n", 1)
    s = s.replace(" * mt8192 LVTS data is reused. No cooling devices yet (no cpufreq): only a\n * critical trip per sensor.",
                  " * mt8192 LVTS data is reused. CPU zones throttle through the MCUPM cpufreq\n"
                  " * driver (passive trip at 85 C); every zone keeps a 'hot' trip at 115 C.")
    # passive trip + cooling map per CPU zone (line based)
    out, zone, k = [], None, 0
    for line in s.split("\n"):
        m = re.match(r"\t\tcpu-([bl])(\d)-thermal \{$", line)
        if m:
            zone = m.groups()
        if zone and line == "\t\t\ttrips {":
            kind, n = zone
            out += [line, f"\t\t\t\tcpu_{kind}{n}_alert: trip-alert {{", "\t\t\t\t\ttemperature = <85000>;",
                    "\t\t\t\t\thysteresis = <2000>;", '\t\t\t\t\ttype = "passive";', "\t\t\t\t};"]
            continue
        if zone and line == "\t\t};":
            kind, n = zone
            devs = (["<&cpu4 THERMAL_NO_LIMIT THERMAL_NO_LIMIT>", "<&cpu7 THERMAL_NO_LIMIT THERMAL_NO_LIMIT>"]
                    if kind == "b" else ["<&cpu0 THERMAL_NO_LIMIT THERMAL_NO_LIMIT>"])
            out += ["", "\t\t\tcooling-maps {", "\t\t\t\tmap0 {", f"\t\t\t\t\ttrip = <&cpu_{kind}{n}_alert>;",
                    "\t\t\t\t\tcooling-device = " + ",\n\t\t\t\t\t\t\t ".join(devs) + ";",
                    "\t\t\t\t};", "\t\t\t};"]
            zone = None; k += 1
        out.append(line)
    s = "\n".join(out)
    assert k == 8, k
    s = s.rstrip()
    s += "\n\n" + "".join(f"&cpu{i} {{\n\t#cooling-cells = <2>;\n}};\n\n" for i in range(8))
    return s.rstrip() + "\n"
edit("arch/arm64/boot/dts/mediatek/mt6893-lvts.dtsi", lvts)

edit("arch/arm64/boot/dts/mediatek/mt6893-oneplus-denniz.dts", lambda s: s.rstrip() + """

/ {
	/* CPU DVFS through the MCUPM firmware: CSRAM (OPP tables, per-cluster requests), MCUPM cfg
	 * (mailbox doorbell/status) and MCUPM mailbox SRAM. LL + CCI run from VPROC2/VSRAM2,
	 * L + B from VPROC1/VSRAM1; the driver only reads them (the firmware drives them). */
	mcupm-cpufreq@11bc00 {
		compatible = "mediatek,mt6893-mcupm-cpufreq";
		reg = <0x0 0x0011bc00 0x0 0x1400>, <0x0 0x10300000 0x0 0x200>, <0x0 0x1031fc00 0x0 0x400>;
		reg-names = "csram", "mcupm-cfg", "mcupm-mbox";
		vproc1-supply = <&mt6315_6_vbuck1>;
		vproc2-supply = <&mt6315_7_vbuck3>;
		vsram1-supply = <&mt_pmic_vsram_proc1_ldo_reg>;
		vsram2-supply = <&mt_pmic_vsram_proc2_ldo_reg>;
	};
};
""")
print("edits ok")
