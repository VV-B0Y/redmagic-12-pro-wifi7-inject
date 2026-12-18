// SPDX-License-Identifier: GPL-2.0
/*
 * rm12_cfr_enable — enable the CFR (channel-frequency-response) feature on the
 * stock qca_cld3_fig_v2 driver at runtime, RAM-only and fully reversible.
 *
 * Unlike spectral (whose psoc-level target object was never built at boot and
 * cannot be reconstructed), the CFR *psoc* component already exists at boot
 * (created unconditionally). Only the per-pdev CFR component is skipped because
 * the feature ships disabled. This module rebuilds just that:
 *
 *   apply (flip=1):
 *     1. save cfg_psoc_get_values(psoc)[3680] (CFR ini-disable byte) and the
 *        pdev enable word *(u32*)(pdev+0x10).
 *     2. clear bit[pdev_id] of cfg[3680] so wlan_cfr_pdev_obj_create_handler's
 *        gate passes.
 *     3. call wlan_cfr_pdev_obj_create_handler(pdev) -> builds the 2792-byte
 *        pdev CFR priv + per-peer LUT + locks, sets pdev+0x10 bit0 (enabled).
 *     4. verify via wlan_cfr_is_feature_disabled(pdev)==0 and pdev comp[0x1e]!=NULL.
 *
 *   teardown (unload) — order matters: destroy FIRST (it bails if already
 *   disabled), THEN restore the flag + cfg byte:
 *     1. wlan_cfr_pdev_obj_destroy_handler(pdev) -> frees LUT/locks/priv, detaches.
 *     2. restore *(u32*)(pdev+0x10) to the saved boot value.
 *     3. restore cfg[3680] to the saved boot value.
 *
 * Note: pdev-create is pure host-side UMAC allocation (no target_if / WMI /
 * firmware calls — confirmed by disasm), so creating the component does NOT by
 * itself start any capture or touch the radio. Actual CFR capture is a separate
 * later step. A reboot wipes this module regardless (temp-root is per-boot).
 *
 * RE: docs/superpowers/specs/2026-12-09-m1-constants.md + on-device disasm.
 *
 * params (hex symbol addresses, no 0x prefix):
 *   s_get_psoc = wlan_objmgr_get_psoc_by_id
 *   s_put_psoc = wlan_objmgr_psoc_release_ref
 *   s_get_pdev = wlan_objmgr_get_pdev_by_id
 *   s_put_pdev = wlan_objmgr_pdev_release_ref
 *   s_cfg_get  = cfg_psoc_get_values
 *   s_is_dis   = wlan_cfr_is_feature_disabled          (oracle; arg = pdev)
 *   s_create   = wlan_cfr_pdev_obj_create_handler
 *   s_destroy  = wlan_cfr_pdev_obj_destroy_handler
 *   s_pdev_comp= wlan_objmgr_pdev_get_comp_private_obj
 *   pdev_id (default 0)   flip: 1=enable (default), 0=read-only diagnostic
 * readback (0444): st_before, st_after, st_rc_create, st_comp, st_cfg_bit
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/errno.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("rm12");
MODULE_DESCRIPTION("Enable CFR on the stock qca_cld3 driver (RAM-only, reversible)");

#define CFG_CFR_DISABLE_OFF 3680    /* cfg_psoc_get_values(psoc)[3680], bit[pdev_id] */
#define COMP_CFR            0x1e     /* WLAN_UMAC_COMP_CFR */
#define PDEV_EN_OFF         0x10     /* *(u32*)(pdev+0x10): bit0 = CFR enabled */

static char *s_get_psoc, *s_put_psoc, *s_get_pdev, *s_put_pdev, *s_cfg_get;
static char *s_is_dis, *s_create, *s_destroy, *s_pdev_comp;
module_param(s_get_psoc, charp, 0444);
module_param(s_put_psoc, charp, 0444);
module_param(s_get_pdev, charp, 0444);
module_param(s_put_pdev, charp, 0444);
module_param(s_cfg_get, charp, 0444);
module_param(s_is_dis, charp, 0444);
module_param(s_create, charp, 0444);
module_param(s_destroy, charp, 0444);
module_param(s_pdev_comp, charp, 0444);

static unsigned int pdev_id;
module_param(pdev_id, uint, 0444);
static unsigned int flip = 1;
module_param(flip, uint, 0444);
MODULE_PARM_DESC(flip, "1=enable CFR (default), 0=read-only diagnostic");

static int st_before = -1, st_after = -1, st_rc_create = -1, st_comp = -1, st_cfg_bit = -1;
module_param(st_before, int, 0444);
module_param(st_after, int, 0444);
module_param(st_rc_create, int, 0444);
module_param(st_comp, int, 0444);
module_param(st_cfg_bit, int, 0444);

typedef void *(*get_psoc_t)(u8, int);
typedef void  (*put_psoc_t)(void *, int);
typedef void *(*get_pdev_t)(void *, u8, int);
typedef void  (*put_pdev_t)(void *, int);
typedef void *(*cfg_get_t)(void *);
typedef bool  (*is_dis_t)(void *);
typedef int   (*handler_t)(void *, void *);
typedef void *(*comp_get_t)(void *, int);

static get_psoc_t fn_get_psoc;
static put_psoc_t fn_put_psoc;
static get_pdev_t fn_get_pdev;
static put_pdev_t fn_put_pdev;
static cfg_get_t  fn_cfg_get;
static is_dis_t   fn_is_dis;
static handler_t  fn_create, fn_destroy;
static comp_get_t fn_pdev_comp;

static u8   saved_cfg;          /* cfg[3680] boot value */
static u32  saved_pdev_en;      /* *(u32*)(pdev+0x10) boot value */
static bool did_create;         /* pdev CFR component was built */
static bool did_cfg;            /* cfg byte / pdev word were changed */

static unsigned long parse_hex(const char *s)
{
	unsigned long v = 0;

	if (!s || kstrtoul(s, 16, &v))
		return 0;
	return v;
}

static __nocfi int rm12_cfr_apply(bool do_enable)
{
	void *psoc, *pdev, *cfg, *comp;
	u8 *cfgp;
	u32 *enp;
	int before, bit;

	psoc = fn_get_psoc(0, 4);
	if (!psoc) { pr_err("rm12_cfr_enable: get_psoc NULL\n"); return -ENODEV; }
	pdev = fn_get_pdev(psoc, (u8)pdev_id, 4);
	if (!pdev) { pr_err("rm12_cfr_enable: get_pdev NULL\n"); fn_put_psoc(psoc, 4); return -ENODEV; }

	cfg = fn_cfg_get(psoc);
	if (!cfg) { pr_err("rm12_cfr_enable: cfg NULL\n"); fn_put_pdev(pdev, 4); fn_put_psoc(psoc, 4); return -ENODEV; }
	cfgp = (u8 *)cfg + CFG_CFR_DISABLE_OFF;
	enp  = (u32 *)((u8 *)pdev + PDEV_EN_OFF);

	before = fn_is_dis(pdev) ? 1 : 0;
	bit = (*cfgp >> (pdev_id & 31)) & 1;
	st_before = before;
	st_cfg_bit = bit;
	pr_info("rm12_cfr_enable: psoc=%px pdev=%px cfg[3680]=0x%02x bit[%u]=%d disabled=%d pdev+0x10=0x%08x\n",
		psoc, pdev, *cfgp, pdev_id, bit, before, *enp);

	if (!do_enable)
		goto out;

	/* save boot state */
	saved_cfg = *cfgp;
	saved_pdev_en = *enp;

	/* clear only bit[pdev_id] so the create-handler gate passes */
	WRITE_ONCE(*cfgp, (u8)(saved_cfg & ~(1u << (pdev_id & 31))));
	did_cfg = true;

	st_rc_create = fn_create(pdev, NULL);
	comp = fn_pdev_comp ? fn_pdev_comp(pdev, COMP_CFR) : NULL;
	st_after = fn_is_dis(pdev) ? 1 : 0;
	st_comp = comp ? 1 : 0;
	pr_info("rm12_cfr_enable: pdev_obj_create -> %d, disabled(after)=%d comp[0x1e]=%px pdev+0x10=0x%08x\n",
		st_rc_create, st_after, comp, *enp);

	if (st_rc_create == 0 && comp && st_after == 0) {
		did_create = true;
		pr_info("rm12_cfr_enable: CFR ENABLED + pdev component built (reversible on unload)\n");
	} else {
		/* create did not take: roll back immediately */
		pr_err("rm12_cfr_enable: create did not take (rc=%d comp=%px disabled=%d); rolling back\n",
		       st_rc_create, comp, st_after);
		if (comp && fn_destroy)
			fn_destroy(pdev, NULL);
		WRITE_ONCE(*enp, saved_pdev_en);
		WRITE_ONCE(*cfgp, saved_cfg);
		did_cfg = false;
		fn_put_pdev(pdev, 4);
		fn_put_psoc(psoc, 4);
		return -EIO;
	}

out:
	fn_put_pdev(pdev, 4);
	fn_put_psoc(psoc, 4);
	return 0;
}

static __nocfi void rm12_cfr_teardown(void)
{
	void *psoc, *pdev, *cfg;

	if (!did_create && !did_cfg)
		return;

	psoc = fn_get_psoc(0, 4);
	if (!psoc) { pr_err("rm12_cfr_enable: teardown get_psoc NULL (state NOT restored!)\n"); return; }
	pdev = fn_get_pdev(psoc, (u8)pdev_id, 4);
	if (!pdev) { pr_err("rm12_cfr_enable: teardown get_pdev NULL (state NOT restored!)\n"); fn_put_psoc(psoc, 4); return; }

	/* 1. destroy while the feature is still enabled (destroy bails if disabled) */
	if (did_create && fn_destroy) {
		int rc = fn_destroy(pdev, NULL);

		pr_info("rm12_cfr_enable: pdev_obj_destroy -> %d\n", rc);
		did_create = false;
	}
	/* 2. restore enable word, then 3. restore cfg byte */
	if (did_cfg) {
		WRITE_ONCE(*(u32 *)((u8 *)pdev + PDEV_EN_OFF), saved_pdev_en);
		cfg = fn_cfg_get(psoc);
		if (cfg)
			WRITE_ONCE(*((u8 *)cfg + CFG_CFR_DISABLE_OFF), saved_cfg);
		did_cfg = false;
		pr_info("rm12_cfr_enable: restored pdev+0x10=0x%08x cfg[3680]=0x%02x\n",
			saved_pdev_en, saved_cfg);
	}

	fn_put_pdev(pdev, 4);
	fn_put_psoc(psoc, 4);
}

static int __init rm12_cfr_init(void)
{
	fn_get_psoc  = (void *)parse_hex(s_get_psoc);
	fn_put_psoc  = (void *)parse_hex(s_put_psoc);
	fn_get_pdev  = (void *)parse_hex(s_get_pdev);
	fn_put_pdev  = (void *)parse_hex(s_put_pdev);
	fn_cfg_get   = (void *)parse_hex(s_cfg_get);
	fn_is_dis    = (void *)parse_hex(s_is_dis);
	fn_create    = (void *)parse_hex(s_create);
	fn_destroy   = (void *)parse_hex(s_destroy);
	fn_pdev_comp = (void *)parse_hex(s_pdev_comp);

	if (!fn_get_psoc || !fn_put_psoc || !fn_get_pdev || !fn_put_pdev ||
	    !fn_cfg_get || !fn_is_dis || !fn_create || !fn_destroy) {
		pr_err("rm12_cfr_enable: missing required symbol address param\n");
		return -EINVAL;
	}

	return rm12_cfr_apply(flip != 0);
}

static void __exit rm12_cfr_exit(void)
{
	rm12_cfr_teardown();
	pr_info("rm12_cfr_enable: unloaded\n");
}

module_init(rm12_cfr_init);
module_exit(rm12_cfr_exit);
