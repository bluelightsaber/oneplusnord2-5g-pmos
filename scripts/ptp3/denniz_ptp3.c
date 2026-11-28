// SPDX-License-Identifier: GPL-2.0
/*
 * denniz_ptp3: replay the MediaTek MT6893 vendor PTP3 boot configuration
 * (CTT, DRCC, BRISKET2, CINST, PDP, DT, IG/LRE) through the ATF SiP call
 * MTK_SIP_KERNEL_PTP3_CONTROL, exactly as the vendor 4.14 kernel's mt-ptp3
 * driver does at probe with the values from the vendor device tree
 * (node "ptp3", compatible "mediatek,ptp3").
 *
 * mode=0 (default): read-back only (no writes).
 * mode=1: apply the vendor configuration, then read back.
 *
 * Feature/group numbering is taken from the vendor headers
 * drivers/misc/mediatek/base/power/ptp3_v1/mt6893/inc/*.h.
 */
#include <linux/module.h>
#include <linux/arm-smccc.h>

#define SIP_PTP3 0xC2000522

enum { F_PTP3, F_BRISKET2, F_ADCC, F_FLL, F_CTT, F_DRCC, F_CINST, F_DT, F_PDP, F_IGLRE };

static int mode;
module_param(mode, int, 0444);
MODULE_PARM_DESC(mode, "0 = read back only, 1 = apply vendor config");

static int verbose = 1;
module_param(verbose, int, 0444);

static unsigned long ptp3(u32 feat, u32 x2, u32 x3, u32 x4)
{
	struct arm_smccc_res res;

	arm_smccc_smc(SIP_PTP3, feat, x2, x3, x4, 0, 0, 0, &res);
	if (verbose > 1)
		pr_info("smc(f%u,%u,%u,%u) = 0x%lx\n", feat, x2, x3, x4, res.a0);
	return res.a0;
}

static void readback(const char *tag)
{
	int n;

	/* CINST (cpus 4-7): *_R groups, args (group, 0, cpu) */
	for (n = 4; n <= 7; n++)
		pr_info("%s cinst cpu%d ls_en=%lx ls_cr=%lx ls_per=%lx vx_en=%lx vx_cr=%lx vx_per=%lx\n",
			tag, n, ptp3(F_CINST, 1, 0, n), ptp3(F_CINST, 3, 0, n),
			ptp3(F_CINST, 5, 0, n), ptp3(F_CINST, 7, 0, n),
			ptp3(F_CINST, 9, 0, n), ptp3(F_CINST, 11, 0, n));
	/* CTT (n 0-3): CTT_R_CFG 1, R_IMAX 3, R_TMAX 5, R_IMAX_DELTA 7, R_TMAX_DELTA 9 */
	for (n = 0; n < 4; n++)
		pr_info("%s ctt%d cfg=%lx imax=%lx tmax=%lx imaxd=%lx tmaxd=%lx\n",
			tag, n, ptp3(F_CTT, 1, 0, n), ptp3(F_CTT, 3, 0, n),
			ptp3(F_CTT, 5, 0, n), ptp3(F_CTT, 7, 0, n),
			ptp3(F_CTT, 9, 0, n));
	/* PDP / DT (n 0-7): RW_READ 0, RW_PINCTL_READ 2 */
	for (n = 0; n < 8; n++)
		pr_info("%s cpu%d pdp=%lx pdp_pin=%lx dt=%lx dt_pin=%lx\n",
			tag, n, ptp3(F_PDP, 0, 0, n), ptp3(F_PDP, 2, 0, n),
			ptp3(F_DT, 0, 0, n), ptp3(F_DT, 2, 0, n));
	/* IG/LRE (n 0-3): IG_R_CFG 1, LRE_R_CFG 3 */
	for (n = 0; n < 4; n++)
		pr_info("%s iglre%d ig=%lx lre=%lx\n", tag, n,
			ptp3(F_IGLRE, 1, 0, n), ptp3(F_IGLRE, 3, 0, n));
}

static void apply(void)
{
	/* vendor DT values */
	const u32 cttBitEn = 0x0f, cttImax = 0x1ffe, cttTmax = 0xff;
	const u32 cttImaxDelta = 0xc8, cttTmaxDelta = 0x0a;
	const u32 drcc_state = 0x00;
	const u32 pdp_state = 0xf2, pdp_pin = 0x00, dt_state = 0xf1, dt_pin = 0x00;
	const u32 igBitEn = 0xf0, lreBitEn = 0xf0;
	/* CINST: (group, value) pairs exactly as logged by the vendor kernel */
	static const u32 cinst[][2] = {
		{0, 1}, {2, 255}, {4, 255}, {6, 1}, {8, 255}, {10, 255},
		{15, 0}, {17, 255}, {19, 0}, {21, 255}, {23, 0}, {25, 0},
	};
	int n, i;

	/* vendor probe order: adcc(no-op), fll(no-op), ctt, drcc, brisket2, cinst, pdp, dt, iglre */
	for (n = 0; n < 4; n++)
		ptp3(F_CTT, 0 /* CTT_CFG */, (cttBitEn >> n) & 1, n);
	for (n = 0; n < 4; n++)
		ptp3(F_CTT, 2 /* CTT_IMAX */, cttImax, n);
	for (n = 0; n < 4; n++)
		ptp3(F_CTT, 4 /* CTT_TMAX */, cttTmax, n);
	for (n = 0; n < 4; n++)
		ptp3(F_CTT, 6 /* CTT_IMAX_DELTA */, cttImaxDelta, n);
	for (n = 0; n < 4; n++)
		ptp3(F_CTT, 8 /* CTT_TMAX_DELTA */, cttTmaxDelta, n);

	for (n = 0; n < 8; n++)	/* DrccEnable; Vref/Code/EdgeSel = 0xff are skipped by the vendor */
		ptp3(F_DRCC, 0, (drcc_state >> n) & 1, n);

	/* brisket2_InitPath = 0x10 -> skipped by the vendor */

	for (i = 0; i < ARRAY_SIZE(cinst); i++)
		for (n = 4; n <= 7; n++)
			ptp3(F_CINST, cinst[i][0], cinst[i][1], n);

	for (n = 0; n < 8; n++)
		ptp3(F_PDP, 1 /* PDP_RW_WRITE */, (pdp_state >> n) & 1, n);
	for (n = 0; n < 8; n++)
		ptp3(F_PDP, 3 /* PDP_RW_PINCTL_WRITE */, (pdp_pin >> n) & 1, n);

	for (n = 0; n < 8; n++)
		ptp3(F_DT, 1 /* DT_RW_WRITE */, (dt_state >> n) & 1, n);
	for (n = 0; n < 8; n++)
		ptp3(F_DT, 3 /* DT_RW_PINCTL_WRITE */, (dt_pin >> n) & 1, n);

	/* the vendor masks with 0x10 (sic), so every instance gets 0x10 */
	for (n = 0; n < 4; n++)
		ptp3(F_IGLRE, 0 /* IG_CFG */, (igBitEn >> n) & 0x10, n);
	for (n = 0; n < 4; n++)
		ptp3(F_IGLRE, 2 /* LRE_CFG */, (lreBitEn >> n) & 0x10, n);
	pr_info("vendor PTP3 configuration applied\n");
}

static int __init denniz_ptp3_init(void)
{
	readback("before");
	if (mode == 1) {
		apply();
		readback("after");
	}
	return 0;
}

static void __exit denniz_ptp3_exit(void)
{
}

module_init(denniz_ptp3_init);
module_exit(denniz_ptp3_exit);
MODULE_DESCRIPTION("Replay MT6893 vendor PTP3 ATF configuration");
MODULE_LICENSE("GPL");
