// SPDX-License-Identifier: GPL-2.0
/*
 * rm12_cfr_capture — bring the CFR capture path UP on the stock qca_cld3_fig_v2
 * driver at runtime, RAM-only and fully reversible. Supersedes rm12_cfr_enable
 * (rmmod that first): this does the whole stack in one module.
 *
 * Why a second stage: rm12_cfr_enable proved the pdev CFR *component* can be
 * built and the enable flag made to stick. But target_if_cfr_init_pdev (the
 * DBR-ring / WMI-subscribe / streamfs plumbing) only runs its real body when the
 * feature is ENABLED (it checks wlan_cfr_is_feature_disabled) — and CFR shipped
 * disabled, so at boot it took the bail path and never wired the capture path.
 * This module enables + builds the component + then drives cfr_initialize_pdev
 * to wire that plumbing the driver's own way.
 *
 *   apply (flip=1):
 *     1. save cfg[3680] + pdev+0x10 (boot values), clear bit[pdev_id] of cfg.
 *     2. wlan_cfr_pdev_obj_create_handler(pdev)  -> builds pdev CFR priv + LUT.
 *        verify is_feature_disabled==0 and comp[0x1e]!=NULL.
 *     3. cfr_initialize_pdev(pdev) -> tgt_cfr_init_pdev -> target_if_cfr_init_pdev:
 *        DBR ring registration + WMI subscribe + streamfs create. rc==0 == wired.
 *        target_if guards on chip target-type support; if unsupported it bails
 *        before touching firmware (returns non-zero), and we roll back.
 *
 *   teardown (unload) — gates require: everything that gates on the enable bit
 *   must run BEFORE the flag is restored:
 *     1. cfr_deinitialize_pdev(pdev)   -> tgt_cfr_deinit_pdev (undo DBR/WMI)
 *     2. cfr_streamfs_remove(pdev)     -> remove the relayfs output file
 *     3. wlan_cfr_pdev_obj_destroy_handler(pdev) -> free LUT/locks/priv, detach
 *     4. restore *(u32*)(pdev+0x10)    -> clears the enable bit
 *     5. restore cfg[3680]             -> restores the ini-disable byte
 *
 * This DOES touch the firmware/WMI/DBR layer (unlike rm12_cfr_enable, which was
 * pure host alloc). It does NOT start any capture or TX — it only brings the
 * capture infrastructure up so a capture can later be triggered (passive TA/RA,
 * RX-only). A reboot wipes this module regardless (temp-root is per-boot).
 *
 * RE: on-device disasm of wlan_cfr_pdev_open/close, cfr_initialize/deinitialize_pdev,
 * target_if_cfr_init_pdev; docs/superpowers/specs/2026-12-09-m1-constants.md.
 *
 * params (hex symbol addresses, no 0x prefix):
 *   s_get_psoc  = wlan_objmgr_get_psoc_by_id
 *   s_put_psoc  = wlan_objmgr_psoc_release_ref
 *   s_get_pdev  = wlan_objmgr_get_pdev_by_id
 *   s_put_pdev  = wlan_objmgr_pdev_release_ref
 *   s_cfg_get   = cfg_psoc_get_values
 *   s_is_dis    = wlan_cfr_is_feature_disabled            (arg = pdev)
 *   s_create    = wlan_cfr_pdev_obj_create_handler
 *   s_destroy   = wlan_cfr_pdev_obj_destroy_handler
 *   s_pdev_comp = wlan_objmgr_pdev_get_comp_private_obj
 *   s_init      = cfr_initialize_pdev                     (arg = pdev)
 *   s_deinit    = cfr_deinitialize_pdev                   (arg = pdev)
 *   s_sfs_rm    = cfr_streamfs_remove                     (arg = pdev)
 *   pdev_id (default 0)   flip: 1=bring up (default), 0=read-only
 * readback (0444): st_before, st_cfg_bit, st_rc_create, st_after, st_comp, st_rc_init
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/errno.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("rm12");
MODULE_DESCRIPTION("Bring up CFR capture path on stock qca_cld3 (RAM-only, reversible)");

#define CFG_CFR_DISABLE_OFF 3680
#define COMP_CFR            0x1e
#define PDEV_EN_OFF         0x10

static char *s_get_psoc, *s_put_psoc, *s_get_pdev, *s_put_pdev, *s_cfg_get;
static char *s_is_dis, *s_create, *s_destroy, *s_pdev_comp;
static char *s_init, *s_deinit, *s_sfs_rm;
module_param(s_get_psoc, charp, 0444);
module_param(s_put_psoc, charp, 0444);
module_param(s_get_pdev, charp, 0444);
module_param(s_put_pdev, charp, 0444);
module_param(s_cfg_get, charp, 0444);
module_param(s_is_dis, charp, 0444);
module_param(s_create, charp, 0444);
module_param(s_destroy, charp, 0444);
module_param(s_pdev_comp, charp, 0444);
module_param(s_init, charp, 0444);
module_param(s_deinit, charp, 0444);
module_param(s_sfs_rm, charp, 0444);

static unsigned int pdev_id;
module_param(pdev_id, uint, 0444);
static unsigned int flip = 1;
module_param(flip, uint, 0444);
MODULE_PARM_DESC(flip, "1=bring CFR capture path up (default), 0=read-only");

#define CFR_EGRESS_CB_OFF   872   /* pcfr+872: registered egress callback (blr target) */

static int st_before = -1, st_cfg_bit = -1, st_rc_create = -1, st_after = -1;
static int st_comp = -1, st_rc_init = -1;
module_param(st_before, int, 0444);
module_param(st_cfg_bit, int, 0444);
module_param(st_rc_create, int, 0444);
module_param(st_after, int, 0444);
module_param(st_comp, int, 0444);
module_param(st_rc_init, int, 0444);
/* egress callback pointer read after init (logged to dmesg; resolve vs kallsyms) */
static unsigned long st_egress_cb;

typedef void *(*get_psoc_t)(u8, int);
typedef void  (*put_psoc_t)(void *, int);
typedef void *(*get_pdev_t)(void *, u8, int);
typedef void  (*put_pdev_t)(void *, int);
typedef void *(*cfg_get_t)(void *);
typedef bool  (*is_dis_t)(void *);
typedef int   (*handler_t)(void *, void *);
typedef void *(*comp_get_t)(void *, int);
typedef int   (*pdev_fn_t)(void *);

static get_psoc_t fn_get_psoc;
static put_psoc_t fn_put_psoc;
static get_pdev_t fn_get_pdev;
static put_pdev_t fn_put_pdev;
static cfg_get_t  fn_cfg_get;
static is_dis_t   fn_is_dis;
static handler_t  fn_create, fn_destroy;
static comp_get_t fn_pdev_comp;
static pdev_fn_t  fn_init, fn_deinit, fn_sfs_rm;

static u8   saved_cfg;
static u32  saved_pdev_en;
static bool did_create;
static bool did_init;
static bool did_cfg;

static unsigned long parse_hex(const char *s)
{
	unsigned long v = 0;

	if (!s || kstrtoul(s, 16, &v))
		return 0;
	return v;
}

static __nocfi int rm12_cfr_apply(bool do_up)
{
	void *psoc, *pdev, *cfg, *comp;
	u8 *cfgp;
	u32 *enp;

	psoc = fn_get_psoc(0, 4);
	if (!psoc) { pr_err("rm12_cfr_capture: get_psoc NULL\n"); return -ENODEV; }
	pdev = fn_get_pdev(psoc, (u8)pdev_id, 4);
	if (!pdev) { pr_err("rm12_cfr_capture: get_pdev NULL\n"); fn_put_psoc(psoc, 4); return -ENODEV; }
	cfg = fn_cfg_get(psoc);
	if (!cfg) { pr_err("rm12_cfr_capture: cfg NULL\n"); fn_put_pdev(pdev, 4); fn_put_psoc(psoc, 4); return -ENODEV; }
	cfgp = (u8 *)cfg + CFG_CFR_DISABLE_OFF;
	enp  = (u32 *)((u8 *)pdev + PDEV_EN_OFF);

	st_before = fn_is_dis(pdev) ? 1 : 0;
	st_cfg_bit = (*cfgp >> (pdev_id & 31)) & 1;
	pr_info("rm12_cfr_capture: psoc=%px pdev=%px cfg[3680]=0x%02x bit[%u]=%d disabled=%d pdev+0x10=0x%08x\n",
		psoc, pdev, *cfgp, pdev_id, st_cfg_bit, st_before, *enp);

	if (!do_up)
		goto out;

	saved_cfg = *cfgp;
	saved_pdev_en = *enp;
	WRITE_ONCE(*cfgp, (u8)(saved_cfg & ~(1u << (pdev_id & 31))));
	did_cfg = true;

	/* stage 1: build the pdev CFR component */
	st_rc_create = fn_create(pdev, NULL);
	comp = fn_pdev_comp ? fn_pdev_comp(pdev, COMP_CFR) : NULL;
	st_after = fn_is_dis(pdev) ? 1 : 0;
	st_comp = comp ? 1 : 0;
	pr_info("rm12_cfr_capture: obj_create -> %d disabled(after)=%d comp[0x1e]=%px pdev+0x10=0x%08x\n",
		st_rc_create, st_after, comp, *enp);
	if (!(st_rc_create == 0 && comp && st_after == 0)) {
		pr_err("rm12_cfr_capture: component create did not take; rolling back\n");
		if (comp && fn_destroy)
			fn_destroy(pdev, NULL);
		goto rollback;
	}
	did_create = true;

	/* stage 2: wire DBR/WMI/streamfs via the driver's own init */
	st_rc_init = fn_init(pdev);
	pr_info("rm12_cfr_capture: cfr_initialize_pdev -> %d\n", st_rc_init);
	if (st_rc_init != 0) {
		pr_err("rm12_cfr_capture: init failed (rc=%d; chip may not support CFR, or WMI/DBR unavailable); rolling back\n",
		       st_rc_init);
		/* defensive: run the designed deinit cleanup, then streamfs remove */
		if (fn_deinit)
			fn_deinit(pdev);
		if (fn_sfs_rm)
			fn_sfs_rm(pdev);
		if (fn_destroy)
			fn_destroy(pdev, NULL);
		did_create = false;
		goto rollback;
	}
	did_init = true;
	/* read the registered egress callback (informational) */
	comp = fn_pdev_comp ? fn_pdev_comp(pdev, COMP_CFR) : NULL;
	if (comp)
		st_egress_cb = *(unsigned long *)((u8 *)comp + CFR_EGRESS_CB_OFF);
	pr_info("rm12_cfr_capture: CFR capture path UP (component + DBR/WMI/streamfs wired; reversible on unload)\n");
	pr_info("rm12_cfr_capture: egress callback pcfr+872 = 0x%lx (resolve vs kallsyms for sink)\n", st_egress_cb);
	pr_info("rm12_cfr_capture: no capture started and no TX; trigger passively as a separate step\n");

out:
	fn_put_pdev(pdev, 4);
	fn_put_psoc(psoc, 4);
	return 0;

rollback:
	WRITE_ONCE(*enp, saved_pdev_en);
	WRITE_ONCE(*cfgp, saved_cfg);
	did_cfg = false;
	fn_put_pdev(pdev, 4);
	fn_put_psoc(psoc, 4);
	return -EIO;
}

static __nocfi void rm12_cfr_teardown(void)
{
	void *psoc, *pdev, *cfg;

	if (!did_create && !did_init && !did_cfg)
		return;

	psoc = fn_get_psoc(0, 4);
	if (!psoc) { pr_err("rm12_cfr_capture: teardown get_psoc NULL (state NOT restored!)\n"); return; }
	pdev = fn_get_pdev(psoc, (u8)pdev_id, 4);
	if (!pdev) { pr_err("rm12_cfr_capture: teardown get_pdev NULL (state NOT restored!)\n"); fn_put_psoc(psoc, 4); return; }

	/* all gate on the enable bit -> run before restoring the flag */
	if (did_init) {
		if (fn_deinit)
			pr_info("rm12_cfr_capture: cfr_deinitialize_pdev -> %d\n", fn_deinit(pdev));
		if (fn_sfs_rm)
			fn_sfs_rm(pdev);
		did_init = false;
	}
	if (did_create && fn_destroy) {
		pr_info("rm12_cfr_capture: obj_destroy -> %d\n", fn_destroy(pdev, NULL));
		did_create = false;
	}
	if (did_cfg) {
		WRITE_ONCE(*(u32 *)((u8 *)pdev + PDEV_EN_OFF), saved_pdev_en);
		cfg = fn_cfg_get(psoc);
		if (cfg)
			WRITE_ONCE(*((u8 *)cfg + CFG_CFR_DISABLE_OFF), saved_cfg);
		did_cfg = false;
		pr_info("rm12_cfr_capture: restored pdev+0x10=0x%08x cfg[3680]=0x%02x\n",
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
	fn_init      = (void *)parse_hex(s_init);
	fn_deinit    = (void *)parse_hex(s_deinit);
	fn_sfs_rm    = (void *)parse_hex(s_sfs_rm);

	if (!fn_get_psoc || !fn_put_psoc || !fn_get_pdev || !fn_put_pdev ||
	    !fn_cfg_get || !fn_is_dis || !fn_create || !fn_destroy ||
	    !fn_init || !fn_deinit) {
		pr_err("rm12_cfr_capture: missing required symbol address param\n");
		return -EINVAL;
	}

	return rm12_cfr_apply(flip != 0);
}

static void __exit rm12_cfr_exit(void)
{
	rm12_cfr_teardown();
	pr_info("rm12_cfr_capture: unloaded\n");
}

module_init(rm12_cfr_init);
module_exit(rm12_cfr_exit);
