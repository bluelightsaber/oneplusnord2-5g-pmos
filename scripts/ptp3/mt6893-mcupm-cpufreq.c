// SPDX-License-Identifier: GPL-2.0-only
/*
 * MT6893 (Dimensity 1100/1200) CPU frequency scaling through the MCUPM
 * coprocessor firmware ("CPU hybrid DVFS").
 *
 * The MCUPM firmware (loaded by the bootloader) owns the CPU PLLs and the
 * Vproc/Vsram rails. The kernel fills its CSRAM with the OPP tables, sends a
 * few mailbox IPIs to start it, and then requests a frequency by writing an
 * OPP index per cluster into CSRAM. This replays what the vendor 4.14/4.19
 * kernel does in drivers/misc/mediatek/base/power/cpufreq_v1
 * (mtk_cpufreq_hybrid.c, mtk_cpufreq_main.c, mach/mt6893), with the
 * FY_30G26G / CCI_30G26G tables (CPU level 1, efuse 0x40).
 *
 * Clusters: 0 = LL (cpu0-3, A55), 1 = L (cpu4-6, A78), 2 = B (cpu7, A78),
 * 3 = CCI (handled by the firmware from the CCI map). OPP index 0 is the
 * fastest, 15 the slowest.
 */

#include <linux/cpufreq.h>
#include <linux/cpumask.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regulator/consumer.h>

#define NR_CLUSTERS		3	/* exposed to cpufreq */
#define NR_DVFS_CLUSTERS	4	/* + CCI */
#define NR_OPP			16
#define PVT_WORDS_PER_CLUSTER	36

/* CSRAM layout (vendor mtk_cpufreq_hybrid.c) */
#define OFFS_TBL_S		0x0010
#define OFFS_TBL_E		0x0250
#define OFFS_DATA_S		0x02a0
#define OFFS_SCHED_DIS		0x02bc
#define OFFS_PPM_LIMIT_S	0x0320
#define OFFS_CUR_VPROC_S	0x032c
#define OFFS_CUR_FREQ_S		0x0354
#define OFFS_WFI_S		0x037c
#define OFFS_CCI_TBL_S		0x0fa0
#define OFFS_HAS_ADVISE_FREQ_S	0x1218
#define OFFS_CLUSTER_ONOFF_S	0x1224
#define CSRAM_SIZE		0x1400
#define CPUDVFS_CLUSTER_ON	0x43434f4e
#define NOAD			0x4e4f4144

/* MCUPM mailbox (vendor mtk-mbox.c, mcupm_ipi_table.h; direct mode) */
#define MCUPM_RECV_STA		0x074	/* reply pending, write 1 << pin to clear */
#define MCUPM_RECV_SET		0x078
#define MCUPM_SEND_STA		0x150	/* our send still pending */
#define MCUPM_SEND_SET		0x154	/* doorbell */
#define MBOX_PLATFORM		0xe0	/* mbox 0 (CH_S_PLATFORM) in the mbox window */
#define MBOX_CPU_DVFS		0x180	/* mbox 1 (CH_S_CPU_DVFS) */
#define MBOX_REPLY		0x50
#define PIN_PLATFORM		0
#define PIN_CPU_DVFS		1
#define PLATFORM_ALIVE		0xdead

/* CPU-DVFS IPI commands (MSSV numbering, as bound on the vendor kernel) */
#define IPI_DVFS_INIT_PTBL	0
#define IPI_DVFS_INIT		1
#define IPI_INIT_VOLT_SETTING	10
#define CPU_LEVEL		1

/* vendor mtk_cpufreq_opp_pv_table.h, level 1: per cluster 16 x (Vproc code << 16 | MHz), 16 x (clkdiv << 16 | postdiv), 0xffffffff, 3 x 0 */
static const u32 mt6893_pvt_lv1[144] = {
	0x00a007d0, 0x00980708, 0x009506bd, 0x00910659, 0x008d05f5, 0x008a05aa,
	0x00860546, 0x008204e2, 0x007b0433, 0x007803e8, 0x0075039d, 0x00720352,
	0x006e02ee, 0x006b02a3, 0x00680258, 0x006801f4, 0x00010001, 0x00010001,
	0x00010001, 0x00010001, 0x00010002, 0x00010002, 0x00010002, 0x00010002,
	0x00010002, 0x00010002, 0x00010002, 0x00010002, 0x00010002, 0x00010004,
	0x00010004, 0x00010004, 0xffffffff, 0x00000000, 0x00000000, 0x00000000,
	0x00a80a28, 0x00a509cb, 0x00a00932, 0x009b0898, 0x009307c1, 0x008f073f,
	0x008b06cc, 0x00870658, 0x00850601, 0x008205ab, 0x007e0537, 0x0078048a,
	0x00740416, 0x006f0386, 0x006802bc, 0x006801b5, 0x00010001, 0x00010001,
	0x00010001, 0x00010001, 0x00010001, 0x00010001, 0x00010001, 0x00010001,
	0x00010002, 0x00010002, 0x00010002, 0x00010002, 0x00010002, 0x00010002,
	0x00010004, 0x00010004, 0xffffffff, 0x00000000, 0x00000000, 0x00000000,
	0x00a80bb8, 0x00a50b4c, 0x00a00a99, 0x009d0a28, 0x0099099f, 0x009408ec,
	0x0090085d, 0x008c07ce, 0x0087071c, 0x00820660, 0x007e05ca, 0x007b055a,
	0x007804ea, 0x00740454, 0x006f0399, 0x00680293, 0x00010001, 0x00010001,
	0x00010001, 0x00010001, 0x00010001, 0x00010001, 0x00010001, 0x00010001,
	0x00010001, 0x00010001, 0x00010002, 0x00010002, 0x00010002, 0x00010002,
	0x00010002, 0x00010004, 0xffffffff, 0x00000000, 0x00000000, 0x00000000,
	0x00a006a4, 0x00a00604, 0x00a00578, 0x009b052a, 0x00980508, 0x009604e7,
	0x0091049e, 0x008b0444, 0x008603fd, 0x008203b5, 0x007e037f, 0x00790338,
	0x00760302, 0x007302cc, 0x006e0273, 0x00680208, 0x00010001, 0x00010002,
	0x00010002, 0x00010002, 0x00010002, 0x00010002, 0x00010002, 0x00010002,
	0x00010002, 0x00010002, 0x00010002, 0x00010002, 0x00010002, 0x00010004,
	0x00010004, 0x00010004, 0xffffffff, 0x00000000, 0x00000000, 0x00000000,
};

static const u32 mt6893_cci_lv1[128] = {
	0x04030201, 0x08070605, 0x08080808, 0x08080808, 0x04030201, 0x08070605,
	0x0a0a0a0a, 0x0a0a0a0a, 0x04030201, 0x08070605, 0x0a0a0a0a, 0x0a0a0a0a,
	0x04030201, 0x08070605, 0x0b0b0b0a, 0x0b0b0b0b, 0x04030201, 0x08070605,
	0x0c0c0b0a, 0x0c0c0c0c, 0x04030201, 0x08070605, 0x0d0d0b0a, 0x0d0d0d0d,
	0x04030201, 0x08070605, 0x0d0d0b0a, 0x0d0d0d0d, 0x04030201, 0x08070605,
	0x0d0d0b0a, 0x0e0e0e0e, 0x04030201, 0x08070605, 0x0d0d0b0a, 0x0f0f0f0e,
	0x04030201, 0x08070605, 0x0d0d0b0a, 0x0f0f0f0e, 0x04030201, 0x08070605,
	0x0d0d0b0a, 0x0f0f0f0e, 0x04030201, 0x08070605, 0x0d0d0b0a, 0x0f0f0f0e,
	0x04030201, 0x08070605, 0x0d0d0b0a, 0x0f0f0f0e, 0x04030201, 0x08070605,
	0x0d0d0b0a, 0x0f0f0f0e, 0x04030201, 0x08070605, 0x0d0d0b0a, 0x0f0f0f0e,
	0x04030201, 0x08070605, 0x0d0d0b0a, 0x0f0f0f0e, 0x00000000, 0x02010100,
	0x02020202, 0x02020202, 0x00000000, 0x02010100, 0x05050504, 0x05050505,
	0x00000000, 0x02010100, 0x06060604, 0x06060606, 0x00000000, 0x02010100,
	0x06060604, 0x06060606, 0x00000000, 0x02010100, 0x07070604, 0x07070707,
	0x00000000, 0x02010100, 0x08080604, 0x08080808, 0x00000000, 0x02010100,
	0x09080604, 0x09090909, 0x00000000, 0x02010100, 0x09080604, 0x0a0a0a0a,
	0x00000000, 0x02010100, 0x09080604, 0x0c0c0c0a, 0x00000000, 0x02010100,
	0x09080604, 0x0d0d0c0a, 0x00000000, 0x02010100, 0x09080604, 0x0e0e0c0a,
	0x00000000, 0x02010100, 0x09080604, 0x0e0e0c0a, 0x00000000, 0x02010100,
	0x09080604, 0x0f0e0c0a, 0x00000000, 0x02010100, 0x09080604, 0x0f0e0c0a,
	0x00000000, 0x02010100, 0x09080604, 0x0f0e0c0a, 0x00000000, 0x02010100,
	0x09080604, 0x0f0e0c0a,
};


struct mcupm_cpufreq {
	struct device *dev;
	void __iomem *csram;
	void __iomem *cfg;
	void __iomem *mbox;
	struct regulator *vproc1, *vproc2, *vsram1, *vsram2;
	struct mutex ipi_lock;
	struct cpufreq_frequency_table table[NR_CLUSTERS][NR_OPP + 1];
};

static struct mcupm_cpufreq *mcf;

/* initial OPP index per cluster (LL, L, B): the vendor default boot OPPs are high; start low-ish */
static unsigned int boot_idx[NR_CLUSTERS] = { 9, 11, 12 };
module_param_array(boot_idx, uint, NULL, 0444);
MODULE_PARM_DESC(boot_idx, "OPP index (0 = fastest) programmed at init for LL, L, B");

static inline void cs_w(u32 off, u32 val) { writel(val, mcf->csram + off); }
static inline u32 cs_r(u32 off) { return readl(mcf->csram + off); }

static int mcupm_ipi(u32 mb, unsigned int pin, const u32 *w, unsigned int n, u32 *reply)
{
	u32 m = BIT(pin), sta;
	unsigned int i;
	int ret;

	mutex_lock(&mcf->ipi_lock);
	if (readl(mcf->cfg + MCUPM_SEND_STA) & m) {
		ret = -EBUSY;
		goto out;
	}
	writel(0xfeedface, mcf->mbox + mb + MBOX_REPLY);
	for (i = 0; i < n; i++)
		writel(w[i], mcf->mbox + mb + i * 4);
	writel(m, mcf->cfg + MCUPM_SEND_SET);
	ret = readl_poll_timeout(mcf->cfg + MCUPM_RECV_SET, sta, sta & m, 50, 2000000);
	if (reply)
		for (i = 0; i < 4; i++)
			reply[i] = readl(mcf->mbox + mb + MBOX_REPLY + i * 4);
	if (!ret)
		writel(m, mcf->cfg + MCUPM_RECV_STA);
out:
	mutex_unlock(&mcf->ipi_lock);
	if (ret)
		dev_err(mcf->dev, "IPI pin %u cmd %u failed: %d\n", pin, w[0], ret);
	return ret;
}

static int dvfs_ipi(u32 cmd, u32 a0, u32 a1, u32 a2)
{
	u32 w[4] = { cmd, a0, a1, a2 };

	return mcupm_ipi(MBOX_CPU_DVFS, PIN_CPU_DVFS, w, 4, NULL);
}

/* rail voltage in the firmware's unit (10 uV) */
static int rail_10uv(struct regulator *r, const char *name)
{
	int uv = regulator_get_voltage(r);

	if (uv < 500000 || uv > 1200000) {
		dev_err(mcf->dev, "%s reads %d uV, refusing to start DVFS\n", name, uv);
		return -EINVAL;
	}
	return uv / 10;
}

static int mcupm_dvfs_start(void)
{
	u32 alive[3] = { PLATFORM_ALIVE, 0, 0 }, reply[4];
	int vp1, vp2, vs1, vs2, c, ret;
	u32 o;

	if (cs_r(OFFS_DATA_S) == 0x55aa55aa && cs_r(OFFS_CLUSTER_ONOFF_S) == CPUDVFS_CLUSTER_ON &&
	    cs_r(OFFS_TBL_S) == mt6893_pvt_lv1[0]) {
		dev_info(mcf->dev, "MCUPM DVFS already running, not re-initialising\n");
		return 0;
	}

	ret = mcupm_ipi(MBOX_PLATFORM, PIN_PLATFORM, alive, 3, reply);
	if (ret)
		return ret;
	if (reply[0] != 1) {
		dev_err(mcf->dev, "MCUPM alive check replied 0x%x\n", reply[0]);
		return -ENODEV;
	}

	vp1 = rail_10uv(mcf->vproc1, "vproc1");
	vp2 = rail_10uv(mcf->vproc2, "vproc2");
	vs1 = rail_10uv(mcf->vsram1, "vsram1");
	vs2 = rail_10uv(mcf->vsram2, "vsram2");
	if (vp1 < 0 || vp2 < 0 || vs1 < 0 || vs2 < 0)
		return -EINVAL;

	/* init_cpuhvfs_debug_repo() */
	cs_w(0x0, 0x55aa55aa); cs_w(0x4, 0xaa55aa55); cs_w(0x8, 0x55aa55aa); cs_w(0xc, 0xaa55aa55);
	for (o = OFFS_DATA_S; o < CSRAM_SIZE; o += 4)
		cs_w(o, 0);
	cs_w(OFFS_DATA_S, 0x55aa55aa);
	for (c = 0; c < NR_CLUSTERS; c++)	/* PPM limits: (limit 0 << 16) | base NR_OPP - 1 */
		cs_w(OFFS_PPM_LIMIT_S + c * 4, NR_OPP - 1);

	/* cpuhvfs_pvt_tbl_create() */
	for (o = OFFS_TBL_S; o < OFFS_TBL_E; o += 4)
		cs_w(o, 0);
	for (o = 0; o < ARRAY_SIZE(mt6893_pvt_lv1); o++)
		cs_w(OFFS_TBL_S + o * 4, mt6893_pvt_lv1[o]);
	for (o = 0; o < ARRAY_SIZE(mt6893_cci_lv1); o++)
		cs_w(OFFS_CCI_TBL_S + o * 4, mt6893_cci_lv1[o]);

	ret = dvfs_ipi(IPI_DVFS_INIT_PTBL, 0, 0, 0);
	if (ret)
		return ret;
	/* buck/sram current voltages: LL + CCI on VPROC2/VSRAM2, L + B on VPROC1/VSRAM1 */
	ret = dvfs_ipi(IPI_INIT_VOLT_SETTING, 0, vp2, vs2) ?:
	      dvfs_ipi(IPI_INIT_VOLT_SETTING, 1, vp1, vs1) ?:
	      dvfs_ipi(IPI_INIT_VOLT_SETTING, 2, vp1, vs1) ?:
	      dvfs_ipi(IPI_INIT_VOLT_SETTING, 3, vp2, vs2);
	if (ret)
		return ret;

	/* targets and cluster state before INIT, so the firmware never starts from OPP 0 */
	for (c = 0; c < NR_CLUSTERS; c++) {
		cs_w(OFFS_WFI_S + c * 4, min(boot_idx[c], NR_OPP - 1));
		cs_w(OFFS_HAS_ADVISE_FREQ_S + c * 4, NOAD);
		cs_w(OFFS_CLUSTER_ONOFF_S + c * 4, CPUDVFS_CLUSTER_ON);
	}
	ret = dvfs_ipi(IPI_DVFS_INIT, CPU_LEVEL, 0, 0);
	if (ret)
		return ret;
	cs_w(OFFS_SCHED_DIS, 1);	/* no scheduler-assist DVFS (vendor default) */

	msleep(20);
	dev_info(mcf->dev, "MCUPM DVFS started: cur idx %u/%u/%u/%u, vproc %u/%u (10uV), rails were %d/%d/%d/%d\n",
		 cs_r(OFFS_CUR_FREQ_S), cs_r(OFFS_CUR_FREQ_S + 4), cs_r(OFFS_CUR_FREQ_S + 8),
		 cs_r(OFFS_CUR_FREQ_S + 12), cs_r(OFFS_CUR_VPROC_S), cs_r(OFFS_CUR_VPROC_S + 4),
		 vp1, vp2, vs1, vs2);
	return 0;
}

static int cpu_to_cluster(unsigned int cpu)
{
	return cpu < 4 ? 0 : (cpu < 7 ? 1 : 2);
}

static void cluster_cpus(int c, struct cpumask *m)
{
	unsigned int cpu;

	cpumask_clear(m);
	for_each_possible_cpu(cpu)
		if (cpu_to_cluster(cpu) == c)
			cpumask_set_cpu(cpu, m);
}

static int mcf_init(struct cpufreq_policy *policy)
{
	int c = cpu_to_cluster(policy->cpu);

	cluster_cpus(c, policy->cpus);
	policy->driver_data = (void *)(long)c;
	policy->freq_table = mcf->table[c];
	policy->cpuinfo.transition_latency = 1000 * 1000;	/* firmware polls; ~1 ms */
	policy->fast_switch_possible = true;
	return 0;
}

static int mcf_target_index(struct cpufreq_policy *policy, unsigned int index)
{
	int c = (long)policy->driver_data;

	cs_w(OFFS_WFI_S + c * 4, policy->freq_table[index].driver_data);
	return 0;
}

static unsigned int mcf_fast_switch(struct cpufreq_policy *policy, unsigned int target)
{
	int idx = cpufreq_table_find_index_dl(policy, target, false);

	mcf_target_index(policy, idx);
	return policy->freq_table[idx].frequency;
}

static unsigned int mcf_get(unsigned int cpu)
{
	int c = cpu_to_cluster(cpu);
	u32 idx = cs_r(OFFS_CUR_FREQ_S + c * 4);

	if (idx >= NR_OPP)
		return 0;
	return (mt6893_pvt_lv1[c * PVT_WORDS_PER_CLUSTER + idx] & 0xffff) * 1000;
}

static struct cpufreq_driver mcf_driver = {
	.name		= "mt6893-mcupm",
	.flags		= CPUFREQ_NEED_INITIAL_FREQ_CHECK | CPUFREQ_HAVE_GOVERNOR_PER_POLICY |
			  CPUFREQ_IS_COOLING_DEV,
	.verify		= cpufreq_generic_frequency_table_verify,
	.target_index	= mcf_target_index,
	.fast_switch	= mcf_fast_switch,
	.get		= mcf_get,
	.init		= mcf_init,
};

static int mcf_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct resource *r;
	int c, i, ret;

	mcf = devm_kzalloc(dev, sizeof(*mcf), GFP_KERNEL);
	if (!mcf)
		return -ENOMEM;
	mcf->dev = dev;
	mutex_init(&mcf->ipi_lock);

	/* plain ioremap: these windows are shared with nodes the vendor tree also describes */
	r = platform_get_resource_byname(pdev, IORESOURCE_MEM, "csram");
	if (r)
		mcf->csram = devm_ioremap(dev, r->start, resource_size(r));
	r = platform_get_resource_byname(pdev, IORESOURCE_MEM, "mcupm-cfg");
	if (r)
		mcf->cfg = devm_ioremap(dev, r->start, resource_size(r));
	r = platform_get_resource_byname(pdev, IORESOURCE_MEM, "mcupm-mbox");
	if (r)
		mcf->mbox = devm_ioremap(dev, r->start, resource_size(r));
	if (!mcf->csram || !mcf->cfg || !mcf->mbox)
		return dev_err_probe(dev, -ENOMEM, "missing or unmappable reg windows\n");

	mcf->vproc1 = devm_regulator_get(dev, "vproc1");
	mcf->vproc2 = devm_regulator_get(dev, "vproc2");
	mcf->vsram1 = devm_regulator_get(dev, "vsram1");
	mcf->vsram2 = devm_regulator_get(dev, "vsram2");
	if (IS_ERR(mcf->vproc1) || IS_ERR(mcf->vproc2) || IS_ERR(mcf->vsram1) || IS_ERR(mcf->vsram2))
		return dev_err_probe(dev, -EPROBE_DEFER, "rails not available yet\n");

	for (c = 0; c < NR_CLUSTERS; c++) {
		for (i = 0; i < NR_OPP; i++) {
			mcf->table[c][i].frequency =
				(mt6893_pvt_lv1[c * PVT_WORDS_PER_CLUSTER + i] & 0xffff) * 1000;
			mcf->table[c][i].driver_data = i;
		}
		mcf->table[c][NR_OPP].frequency = CPUFREQ_TABLE_END;
	}

	ret = mcupm_dvfs_start();
	if (ret)
		return dev_err_probe(dev, ret, "MCUPM DVFS start failed\n");

	ret = cpufreq_register_driver(&mcf_driver);
	if (ret)
		return dev_err_probe(dev, ret, "cpufreq registration failed\n");
	return 0;
}

static void mcf_remove(struct platform_device *pdev)
{
	cpufreq_unregister_driver(&mcf_driver);
}

static const struct of_device_id mcf_of_match[] = {
	{ .compatible = "mediatek,mt6893-mcupm-cpufreq" },
	{ }
};
MODULE_DEVICE_TABLE(of, mcf_of_match);

static struct platform_driver mcf_platform_driver = {
	.probe	= mcf_probe,
	.remove	= mcf_remove,
	.driver	= {
		.name		= "mt6893-mcupm-cpufreq",
		.of_match_table	= mcf_of_match,
	},
};
module_platform_driver(mcf_platform_driver);

MODULE_DESCRIPTION("MT6893 MCUPM CPU DVFS cpufreq driver");
MODULE_LICENSE("GPL");
