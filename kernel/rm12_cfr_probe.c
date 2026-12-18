// SPDX-License-Identifier: GPL-2.0
/*
 * rm12_cfr_probe — READ-ONLY diagnostic for the CFR (channel-frequency-response)
 * feature state on the stock qca_cld3_fig_v2 driver. Makes NO writes and NO
 * create/destroy calls: it only resolves driver symbols (hex charp params from
 * /proc/kallsyms), acquires the live psoc/pdev via the objmgr getters (balanced
 * ref get/put), reads a few fields, prints them, and returns. rmmod leaves the
 * driver exactly as it was; a reboot wipes it regardless (temp-root is per-boot).
 *
 * Purpose: decide whether CFR is ENABLED or DISABLED at boot on this device,
 * and whether the capture (target_if) layer is wired — before building anything.
 *
 * RE (docs/superpowers/specs/2026-12-09-m1-constants.md + on-device disasm):
 *   - CFR ini disable source:  bit[pdev_id] of cfg_psoc_get_values(psoc)[3680]
 *                              (1 = disabled for that pdev).
 *   - CFR pdev comp id = 0x1e (30). pdev-create attaches a 2792-byte priv and
 *     sets bit0 of pdev+0x10 (the "enabled" flag).
 *   - wlan_cfr_is_feature_disabled(pdev): returns (bit0 of *(u8*)(pdev+0x10))==0.
 *   - capture layer: target_if_cfr_init_pdev reads *(pdev+0x850) (tgt handle)
 *     then an op ptr at *(tgt+0x748); both non-NULL => capture path is wired.
 *
 * params (hex symbol addresses, no 0x prefix):
 *   s_get_psoc   = wlan_objmgr_get_psoc_by_id
 *   s_put_psoc   = wlan_objmgr_psoc_release_ref
 *   s_get_pdev   = wlan_objmgr_get_pdev_by_id
 *   s_put_pdev   = wlan_objmgr_pdev_release_ref
 *   s_cfg_get    = cfg_psoc_get_values
 *   s_is_dis     = wlan_cfr_is_feature_disabled   (oracle; arg = pdev)
 *   s_pdev_comp  = wlan_objmgr_pdev_get_comp_private_obj
 *   s_psoc_comp  = wlan_objmgr_psoc_get_comp_private_obj
 *   pdev_id (default 0)
 * readback (0444): st_cfg_disable_bit, st_oracle_disabled, st_pdev_comp,
 *                  st_psoc_comp, st_tgt_handle, st_cfr_txop
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/errno.h>
#include <linux/uaccess.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("rm12");
MODULE_DESCRIPTION("Read-only CFR feature-state diagnostic for qca_cld3_fig_v2");

#define CFG_CFR_DISABLE_OFF 3680    /* cfg_psoc_get_values(psoc)[3680], bit[pdev_id] */
#define COMP_CFR            0x1e    /* WLAN_UMAC_COMP_CFR */
#define PDEV_TGT_OFF        2128    /* *(pdev + 0x850) = target_if pdev handle */
#define TGT_CFR_OP_OFF      1864    /* *(tgt + 0x748) = CFR tgt op ptr */

static char *s_get_psoc, *s_put_psoc, *s_get_pdev, *s_put_pdev, *s_cfg_get;
static char *s_is_dis, *s_pdev_comp, *s_psoc_comp, *s_cfnf;
module_param(s_get_psoc, charp, 0444);
module_param(s_put_psoc, charp, 0444);
module_param(s_get_pdev, charp, 0444);
module_param(s_put_pdev, charp, 0444);
module_param(s_cfg_get, charp, 0444);
module_param(s_is_dis, charp, 0444);
module_param(s_pdev_comp, charp, 0444);
module_param(s_psoc_comp, charp, 0444);
module_param(s_cfnf, charp, 0444);   /* copy_from_kernel_nofault (optional) */

static unsigned int pdev_id;
module_param(pdev_id, uint, 0444);

static int st_cfg_disable_bit = -1, st_oracle_disabled = -1;
static int st_pdev_comp = -1, st_psoc_comp = -1;
static int st_tgt_handle = -1, st_cfr_txop = -1;
module_param(st_cfg_disable_bit, int, 0444);
module_param(st_oracle_disabled, int, 0444);
module_param(st_pdev_comp, int, 0444);
module_param(st_psoc_comp, int, 0444);
module_param(st_tgt_handle, int, 0444);
module_param(st_cfr_txop, int, 0444);

typedef void *(*get_psoc_t)(u8, int);
typedef void  (*put_psoc_t)(void *, int);
typedef void *(*get_pdev_t)(void *, u8, int);
typedef void  (*put_pdev_t)(void *, int);
typedef void *(*cfg_get_t)(void *);
typedef bool  (*is_dis_t)(void *);
typedef void *(*comp_get_t)(void *, int);
typedef long  (*cfnf_t)(void *, const void *, size_t);

static get_psoc_t fn_get_psoc;
static put_psoc_t fn_put_psoc;
static get_pdev_t fn_get_pdev;
static put_pdev_t fn_put_pdev;
static cfg_get_t  fn_cfg_get;
static is_dis_t   fn_is_dis;
static comp_get_t fn_pdev_comp, fn_psoc_comp;
static cfnf_t     fn_cfnf;

static unsigned long parse_hex(const char *s)
{
	unsigned long v = 0;

	if (!s || kstrtoul(s, 16, &v))
		return 0;
	return v;
}

/* safe kernel read via resolved copy_from_kernel_nofault; false if unavailable */
static __nocfi bool rd_ptr(const void *src, void **out)
{
	return fn_cfnf && fn_cfnf(out, src, sizeof(*out)) == 0;
}

static __nocfi bool rd_u8(const void *src, u8 *out)
{
	return fn_cfnf && fn_cfnf(out, src, sizeof(*out)) == 0;
}

static __nocfi int rm12_cfr_read(void)
{
	void *psoc, *pdev, *cfg, *pdev_comp = NULL, *psoc_comp = NULL;
	void *tgt = NULL, *op = NULL;
	u8 disbyte = 0;
	int bit = -1;

	psoc = fn_get_psoc(0, 4);
	if (!psoc) { pr_err("rm12_cfr_probe: get_psoc NULL\n"); return -ENODEV; }
	pdev = fn_get_pdev(psoc, (u8)pdev_id, 4);
	if (!pdev) { pr_err("rm12_cfr_probe: get_pdev NULL\n"); fn_put_psoc(psoc, 4); return -ENODEV; }

	cfg = fn_cfg_get(psoc);
	if (cfg && rd_u8((u8 *)cfg + CFG_CFR_DISABLE_OFF, &disbyte))
		bit = (disbyte >> (pdev_id & 31)) & 1;
	st_cfg_disable_bit = bit;

	st_oracle_disabled = fn_is_dis(pdev) ? 1 : 0;

	if (fn_pdev_comp)
		pdev_comp = fn_pdev_comp(pdev, COMP_CFR);
	if (fn_psoc_comp)
		psoc_comp = fn_psoc_comp(psoc, COMP_CFR);
	st_pdev_comp = pdev_comp ? 1 : 0;
	st_psoc_comp = psoc_comp ? 1 : 0;

	/* capture-layer readiness (nofault pointer chase) */
	if (rd_ptr((u8 *)pdev + PDEV_TGT_OFF, &tgt) && tgt) {
		st_tgt_handle = 1;
		if (rd_ptr((u8 *)tgt + TGT_CFR_OP_OFF, &op))
			st_cfr_txop = op ? 1 : 0;
	} else {
		st_tgt_handle = 0;
	}

	pr_info("rm12_cfr_probe: psoc=%px pdev=%px cfg=%px pdev_id=%u\n",
		psoc, pdev, cfg, pdev_id);
	pr_info("rm12_cfr_probe: cfg[3680]=0x%02x disable_bit[%u]=%d  oracle_disabled=%d\n",
		disbyte, pdev_id, st_cfg_disable_bit, st_oracle_disabled);
	pr_info("rm12_cfr_probe: pdev_comp[0x1e]=%px (%d)  psoc_comp[0x1e]=%px (%d)\n",
		pdev_comp, st_pdev_comp, psoc_comp, st_psoc_comp);
	pr_info("rm12_cfr_probe: tgt_handle(pdev+0x850)=%px (%d)  cfr_txop(tgt+0x748)=%px (%d)\n",
		tgt, st_tgt_handle, op, st_cfr_txop);
	pr_info("rm12_cfr_probe: VERDICT cfr_%s_at_boot; capture_layer_%s\n",
		(st_oracle_disabled == 0 || st_pdev_comp == 1) ? "ENABLED" : "DISABLED",
		(st_tgt_handle == 1 && st_cfr_txop == 1) ? "WIRED" : "not_wired");

	fn_put_pdev(pdev, 4);
	fn_put_psoc(psoc, 4);
	return 0;
}

static int __init rm12_cfr_init(void)
{
	fn_get_psoc  = (void *)parse_hex(s_get_psoc);
	fn_put_psoc  = (void *)parse_hex(s_put_psoc);
	fn_get_pdev  = (void *)parse_hex(s_get_pdev);
	fn_put_pdev  = (void *)parse_hex(s_put_pdev);
	fn_cfg_get   = (void *)parse_hex(s_cfg_get);
	fn_is_dis    = (void *)parse_hex(s_is_dis);
	fn_pdev_comp = (void *)parse_hex(s_pdev_comp);
	fn_psoc_comp = (void *)parse_hex(s_psoc_comp);
	fn_cfnf      = (void *)parse_hex(s_cfnf);

	if (!fn_get_psoc || !fn_put_psoc || !fn_get_pdev || !fn_put_pdev ||
	    !fn_cfg_get || !fn_is_dis) {
		pr_err("rm12_cfr_probe: missing required symbol address param\n");
		return -EINVAL;
	}

	return rm12_cfr_read();
}

static void __exit rm12_cfr_exit(void)
{
	pr_info("rm12_cfr_probe: unloaded (no state was changed)\n");
}

module_init(rm12_cfr_init);
module_exit(rm12_cfr_exit);
