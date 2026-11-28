// SPDX-License-Identifier: GPL-2.0
/*
 * denniz_eem: MT6893 CPU EEM (MediaTek "SVS"/PTPOD) for the MCUPM DVFS tables.
 *
 * Port of the AP-side part of the vendor 4.14 driver
 * drivers/misc/mediatek/base/power/eem_v2/mt6893 (mtk_eem.c,
 * mtk_eem_internal.c, mtk_eem_platform.c, inc/mtk_eem_config.h):
 *
 *  - efuse data: the PICACHU area written by the preloader
 *    (physical address in EEMSPARE0, words at +0x60000, signature 0xA5),
 *  - per detector (L, BL, B, CCI) the INIT02 phases from the highest
 *    frequency region down, polled instead of interrupt driven,
 *  - VDESIGN30 -> interpolated per-OPP EEM codes -> PMIC codes (6.25 mV),
 *    clamped to [VMIN, VMAX] and never above the default table voltage,
 *  - result written into bits [27:16] of the MCUPM PVT table in CSRAM and
 *    the per-cluster "EEM updated" flag set (cpuhvfs_update_volt()).
 *
 * Not ported: monitor mode (temperature-driven HW re-evaluation) and the
 * dynamic temperature offsets. Instead a static margin is added on top of
 * the INIT02 result (default 3 steps = 18.75 mV, the vendor high-temperature
 * offset) plus the vendor low-temperature offset when the CPU is cold at load.
 *
 * Requires the MCUPM DVFS to be running (mt6893-mcupm-cpufreq loaded).
 *
 * mode=1 (default): run INIT02 and log the tables only, no voltage change.
 * mode=2: also apply. Unloading the module restores the default voltages.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/delay.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/thermal.h>

#define EEM_PA		0x11278000
#define CSRAM_PA	0x0011bc00
#define CSRAM_SIZE	0x1400
#define PICACHU_SIZE	0x80000

/* EEM registers */
#define DESCHAR		0xc00
#define TEMPCHAR	0xc04
#define DETCHAR		0xc08
#define DCCONFIG	0xc10
#define AGECONFIG	0xc14
#define FREQPCT30	0xc18
#define LIMITVALS	0xc20
#define DETWINDOW	0xc28
#define EEMCONFIG	0xc2c
#define RUNCONFIG	0xc34
#define EEMEN		0xc38
#define VDESIGN30	0xc6c
#define EEMINTSTS	0xc54
#define EEMINTEN	0xc5c
#define CHKSHIFT	0xc64
#define CTL0		0xc88
#define EEMCORESEL	0xf00
#define EEMSPARE0	0xf20

/* CSRAM (mt6893-mcupm-cpufreq layout) */
#define OFFS_GUARD	0x02a0
#define OFFS_TBL_S	0x0010
#define OFFS_EEM_S	0x0300
#define PVT_WORDS	36
#define NR_OPP		16
#define NR_PHASE	3

/* vendor constants (mtk_eem_config.h, segment != 0x40) */
#define DETWINDOW_VAL	0xa28
#define DTHI_VAL	0x01
#define DTLO_VAL	0xfe
#define DETMAX_VAL	0xffff
#define AGECONFIG_VAL	0x555555
#define DCCONFIG_VAL	0x1
#define VCO_VAL		0x10
#define DVTFIXED_VAL	0x6
#define VMAX_VAL	0x99
#define VMIN_VAL	0x18
#define EEM_TO_PMIC	64	/* EEM code base 400 mV, PMIC base 0 mV, both 6.25 mV/step */
#define LOW_TEMP_MC	18000

struct det {
	const char *name;
	unsigned int id;		/* EEMCORESEL bank = CSRAM cluster */
	unsigned int nphase;
	unsigned int base_mhz;		/* "max_freq_khz" in the vendor code (MHz, %-base) */
	unsigned int turn[NR_PHASE + 1];
	unsigned int ef[NR_PHASE];	/* devinfo word per INIT02x phase */
	u32 ctl0;
	unsigned int low_temp_off;
	/* computed */
	unsigned int freq[NR_OPP], pct[NR_OPP], orig[NR_OPP];
	unsigned int str[NR_PHASE], end[NR_PHASE], fnd[NR_PHASE], total2;
	unsigned int volt[NR_OPP], pmic[NR_OPP];
	bool ok;
};

static struct det dets[] = {
	{ "L",   0, 2, 1000, { 2000, 1600 },       { 1, 2 },    0xBA98000F, 8 },
	{ "BL",  1, 3, 2600, { 2800, 2600, 1740 }, { 3, 4, 5 }, 0x05400007, 8 },
	{ "B",   2, 3, 2000, { 3000, 2600, 1820 }, { 7, 8, 9 }, 0x00010001, 8 },
	{ "CCI", 3, 3, 1000, { 1700, 1400, 1200 }, { 10, 11, 12 }, 0xBA98000F, 8 },
};

static int mode = 1;
module_param(mode, int, 0444);
MODULE_PARM_DESC(mode, "1 = compute and log only, 2 = apply to the MCUPM tables");
static int margin = 3;
module_param(margin, int, 0444);
MODULE_PARM_DESC(margin, "PMIC steps (6.25 mV) added to the EEM result (0..16)");

static void __iomem *eem, *csram;
static u32 dev[14];
static bool applied;

static inline u32 er(u32 o) { return readl(eem + o); }
static inline void ew(u32 o, u32 v) { writel(v, eem + o); }

static int read_picachu(void)
{
	phys_addr_t pa = er(EEMSPARE0);
	void *pi;
	u32 hdr, cnt, i;

	if (!pa)
		return -ENODEV;
	pi = memremap(pa, PICACHU_SIZE, MEMREMAP_WC);
	if (!pi)
		return -ENOMEM;
	hdr = readl(pi + 0x60000);
	cnt = min_t(u32, (hdr >> 8) & 0xff, ARRAY_SIZE(dev));
	if ((hdr >> 24) != 0xa5 || readl(pi + 0x60004) == 0) {
		pr_err("no PICACHU data at %pa (hdr 0x%08x)\n", &pa, hdr);
		memunmap(pi);
		return -ENODEV;
	}
	for (i = 0; i < cnt; i++)
		dev[i] = readl(pi + 0x60004 + i * 4);
	memunmap(pi);
	pr_info("PICACHU @%pa: %u words, FT_PGM %u\n", &pa, cnt, dev[0] & 0xff);
	return cnt == ARRAY_SIZE(dev) ? 0 : -EINVAL;
}

/* vendor get_freq_table_cpu() */
static void freq_table(struct det *d)
{
	unsigned int i, c = 0;

	for (i = 0; i < NR_OPP; i++) {
		u32 w = readl(csram + OFFS_TBL_S + (d->id * PVT_WORDS + i) * 4);

		d->freq[i] = w & 0xffff;
		d->orig[i] = (w >> 16) & 0xfff;
		for (c = 0; c < d->nphase && d->turn[c]; c++) {
			if (d->freq[i] > d->turn[c] ||
			    (d->freq[i] > d->turn[c + 1] && d->freq[i] <= d->turn[c])) {
				if (!d->fnd[c]) {
					d->str[c] = i;
					d->fnd[c] = 1;
					d->total2 = c;
					if (c)
						d->end[c - 1] = i - 1;
				}
				break;
			}
		}
		d->pct[i] = (u8)((d->freq[i] * 100 + d->base_mhz - 1) / d->base_mhz);
	}
	if (c < NR_PHASE)
		d->end[c] = NR_OPP - 1;
}

/* vendor interpolate() */
static unsigned int interpolate(unsigned int y1, unsigned int y0,
				unsigned int x1, unsigned int x0, unsigned int ym)
{
	unsigned int ratio;

	if (x1 == x0)
		return x1;
	ratio = (((y1 - y0) * 100) + (x1 - x0 - 1)) / (x1 - x0);
	return x1 - ((((y1 - ym) * 10000) + ratio - 1) / ratio) / 100;
}

/* vendor base_ops_switch_bank() + base_ops_set_phase() for INIT02x */
static int run_phase(struct det *d, unsigned int ph)
{
	u32 e = dev[d->ef[ph]], dc = dev[13], cs, sts, en;
	unsigned int i;
	int ret;

	cs = ((er(EEMCORESEL) & ~7u) | d->id | 0x0fff0000) & 0x0fffffff;
	ew(EEMCORESEL, cs);
	if ((er(EEMCORESEL) & 7) != d->id)
		return -EIO;

	ew(DESCHAR, (((e >> 16) & 0xff) << 8) | (e >> 24));		/* BDES, MDES */
	ew(TEMPCHAR, (VCO_VAL << 16) | ((e & 0xff) << 8) | DVTFIXED_VAL);	/* MTDES */
	ew(DETCHAR, (((dc >> 16) & 0xff) << 8) | (dc >> 24));		/* DCBDET, DCMDET */
	ew(DCCONFIG, DCCONFIG_VAL);
	ew(AGECONFIG, AGECONFIG_VAL);
	ew(RUNCONFIG, 0x80000000);					/* AGEM == 0 */
	ew(FREQPCT30, d->fnd[ph] ? ((d->pct[d->str[ph]] | d->pct[d->end[ph]] << 8) & 0xffff) :
		      (d->id == 1 ? 0xe9ea : d->id == 2 ? 0x9e90 : 0));
	ew(LIMITVALS, (VMAX_VAL << 24) | (VMIN_VAL << 16) | (DTHI_VAL << 8) | DTLO_VAL);
	ew(DETWINDOW, DETWINDOW_VAL);
	ew(EEMCONFIG, DETMAX_VAL);
	ew(CHKSHIFT, 0x87);
	ew(CTL0, d->ctl0);
	ew(EEMINTSTS, 0xffffffff);
	ew(EEMINTEN, 0x00005f01);
	ew(EEMEN, 0x5);

	ret = readl_poll_timeout(eem + EEMINTSTS, sts, sts, 20, 100000);
	en = er(EEMEN);
	if (ret || sts != 1 || (en & 7) != 5) {
		pr_err("%s INIT02%u failed: intsts 0x%x en 0x%x (%d)\n", d->name, ph, sts, en, ret);
		ew(EEMEN, 0);
		ew(EEMINTSTS, 0x00ffffff);
		return -EIO;
	}

	/* vendor read_volt_from_VOP() */
	sts = er(VDESIGN30);
	d->volt[d->str[ph]] = sts & 0xff;
	d->volt[d->end[ph]] = (sts >> 8) & 0xff;
	for (i = d->str[ph] + 1; i < d->end[ph]; i++)
		d->volt[i] = interpolate(d->pct[d->str[ph]], d->pct[d->end[ph]],
					 d->volt[d->str[ph]], d->volt[d->end[ph]], d->pct[i]);
	ew(EEMEN, 0);
	ew(EEMINTSTS, 0x1);
	return 0;
}

static int cpu_temp_mc(void)
{
	static const char * const tz[] = { "cpu-l0-thermal", "cpu-b0-thermal" };
	struct thermal_zone_device *z;
	int i, t, max = INT_MIN;

	for (i = 0; i < ARRAY_SIZE(tz); i++) {
		z = thermal_zone_get_zone_by_name(tz[i]);
		if (!IS_ERR(z) && !thermal_zone_get_temp(z, &t) && t > -40000)
			max = max(max, t);
	}
	return max;
}

static int run_det(struct det *d, int extra)
{
	unsigned int ph = d->total2, i;
	int ret;

	/* vendor handle_init02_isr(): from the highest region index down to INIT020 */
	for (;;) {
		if (d->fnd[ph]) {
			ret = run_phase(d, ph);
			if (ret)
				return ret;
		}
		if (ph == 0 || (ph == 1 && !d->fnd[0]))
			break;
		ph--;
	}

	/* vendor get_volt_table_in_thread() */
	if (d->id == 1)
		d->volt[15] = d->volt[14];
	for (i = 0; i < NR_OPP; i++)
		d->pmic[i] = min(clamp(d->volt[i] + extra + EEM_TO_PMIC,
				       (unsigned int)VMIN_VAL + EEM_TO_PMIC,
				       (unsigned int)VMAX_VAL + EEM_TO_PMIC),
				 d->orig[i]);
	for (i = NR_OPP - 1; i > 0; i--)
		if (d->pmic[i] > d->pmic[i - 1])
			d->pmic[i - 1] = d->pmic[i];
	/* sanity: monotonic, inside 550..1200 mV, and nothing absurdly low */
	for (i = 0; i < NR_OPP; i++)
		if (d->pmic[i] < 0x58 || d->pmic[i] > 0xc0 || d->orig[i] - d->pmic[i] > 0x28) {
			pr_err("%s OPP%u: implausible pmic 0x%x (orig 0x%x), not applying\n",
			       d->name, i, d->pmic[i], d->orig[i]);
			return -ERANGE;
		}
	d->ok = true;
	return 0;
}

static void write_tbl(struct det *d, const unsigned int *v)
{
	unsigned int i;

	for (i = 0; i < NR_OPP; i++) {
		void __iomem *a = csram + OFFS_TBL_S + (d->id * PVT_WORDS + i) * 4;

		writel(((v[i] & 0xfff) << 16) | (readl(a) & 0xffff), a);
	}
	writel(1, csram + OFFS_EEM_S + d->id * 4);
}

static int __init denniz_eem_init(void)
{
	int t, extra, ret, i, j;

	eem = ioremap(EEM_PA, 0x1000);
	csram = ioremap(CSRAM_PA, CSRAM_SIZE);
	if (!eem || !csram) {
		ret = -ENOMEM;
		goto err;
	}
	if (readl(csram + OFFS_GUARD) != 0x55aa55aa ||
	    readl(csram) != 0x55aa55aa || (readl(csram + OFFS_TBL_S) & 0xffff) != 2000) {
		pr_err("MCUPM DVFS not running (load mt6893-mcupm-cpufreq first)\n");
		ret = -ENODEV;
		goto err;
	}
	ret = read_picachu();
	if (ret)
		goto err;

	margin = clamp(margin, 0, 16);
	t = cpu_temp_mc();
	extra = margin + (t != INT_MIN && t <= LOW_TEMP_MC ? 8 : 0);
	pr_info("mode %d, margin %d steps, cpu temp %d mC -> offset %d steps\n", mode, margin, t, extra);

	for (i = 0; i < ARRAY_SIZE(dets); i++) {
		struct det *d = &dets[i];

		freq_table(d);
		ret = run_det(d, extra);
		pr_info("%s: regions %u/%u-%u %u/%u-%u %u/%u-%u -> %s\n", d->name,
			d->fnd[0], d->str[0], d->end[0], d->fnd[1], d->str[1], d->end[1],
			d->fnd[2], d->str[2], d->end[2], ret ? "FAILED" : "ok");
		for (j = 0; j < NR_OPP; j++)
			pr_info("%s %2d %4u MHz eem 0x%02x pmic 0x%02x (%u uV) orig 0x%02x (%u uV)\n",
				d->name, j, d->freq[j], d->volt[j], d->pmic[j], d->pmic[j] * 6250,
				d->orig[j], d->orig[j] * 6250);
	}

	if (mode == 2) {
		for (i = 0; i < ARRAY_SIZE(dets); i++)
			if (dets[i].ok) {
				write_tbl(&dets[i], dets[i].pmic);
				applied = true;
			}
		msleep(50);
		pr_info("applied; EEM flags now %x %x %x %x, cur vproc %u/%u (10uV)\n",
			readl(csram + OFFS_EEM_S), readl(csram + OFFS_EEM_S + 4),
			readl(csram + OFFS_EEM_S + 8), readl(csram + OFFS_EEM_S + 12),
			readl(csram + 0x32c), readl(csram + 0x330));
	}
	return 0;
err:
	if (eem)
		iounmap(eem);
	if (csram)
		iounmap(csram);
	return ret;
}

static void __exit denniz_eem_exit(void)
{
	int i;

	if (applied) {
		for (i = 0; i < ARRAY_SIZE(dets); i++)
			if (dets[i].ok)
				write_tbl(&dets[i], dets[i].orig);
		pr_info("default voltages restored\n");
	}
	iounmap(eem);
	iounmap(csram);
}

module_init(denniz_eem_init);
module_exit(denniz_eem_exit);
MODULE_DESCRIPTION("MT6893 CPU EEM (SVS) for the MCUPM DVFS tables");
MODULE_LICENSE("GPL");
