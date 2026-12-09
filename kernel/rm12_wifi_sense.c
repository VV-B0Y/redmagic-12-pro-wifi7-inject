// SPDX-License-Identifier: GPL-2.0
/*
 * rm12_wifi_sense — enable Wi-Fi spectral scan on the stock qca_cld3_fig_v2
 * driver, which ships with the spectral feature disabled in the ini so its
 * component is never built at boot.
 *
 * Companion LKM, RAM-only, reversible. Resolves driver symbols (addresses as
 * hex charp params from /proc/kallsyms) and, on the live objmgr psoc/pdev:
 *   1. zeroes the ini source byte  cfg_psoc_get_values(psoc)[812]  (spectral
 *      disable); everything downstream (init_*_feature_cap, is_disabled) then
 *      computes "enabled".
 *   2. calls wlan_spectral_psoc_obj_create_handler(psoc) then
 *      wlan_spectral_pdev_obj_create_handler(pdev) to BUILD the spectral
 *      component that boot skipped (comp id 0x13).
 * Verifies with the driver's own wlan_spectral_is_feature_disabled_pdev()
 * oracle and by checking the psoc comp-priv slot is now non-NULL.
 * On unload: wlan_spectral_pdev/psoc_obj_destroy_handler() + restore cfg[812].
 *
 * RE: docs/superpowers/specs/2026-12-09-m1-constants.md.
 *
 * params (hex symbol addresses, no 0x prefix):
 *   s_get_psoc=wlan_objmgr_get_psoc_by_id  s_put_psoc=wlan_objmgr_psoc_release_ref
 *   s_get_pdev=wlan_objmgr_get_pdev_by_id  s_put_pdev=wlan_objmgr_pdev_release_ref
 *   s_cfg_get =cfg_psoc_get_values
 *   s_psoc_create=wlan_spectral_psoc_obj_create_handler
 *   s_pdev_create=wlan_spectral_pdev_obj_create_handler
 *   s_psoc_destroy=wlan_spectral_psoc_obj_destroy_handler
 *   s_pdev_destroy=wlan_spectral_pdev_obj_destroy_handler
 *   s_is_dis_pdev =wlan_spectral_is_feature_disabled_pdev  (oracle)
 *   pdev_id (default 0)   flip: 1=enable+init (default), 0=read-only diag
 * readback (0444): st_before, st_after, st_rc_psoc, st_rc_pdev, st_comp, st_cfg
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/errno.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("rm12");
MODULE_DESCRIPTION("Enable + init Wi-Fi spectral on the stock driver (RAM-only, reversible)");

#define CFG_SPECTRAL_DISABLE_OFF 812    /* cfg_psoc_get_values(psoc)[812] */
#define COMP_SPECTRAL            0x13   /* WLAN_UMAC_COMP_SPECTRAL */
#define PSOC_COMP_ARR            2144   /* psoc comp-priv array base */

static char *s_get_psoc, *s_put_psoc, *s_get_pdev, *s_put_pdev, *s_cfg_get;
static char *s_psoc_create, *s_pdev_create, *s_psoc_destroy, *s_pdev_destroy;
static char *s_is_dis_pdev;
module_param(s_get_psoc, charp, 0444);
module_param(s_put_psoc, charp, 0444);
module_param(s_get_pdev, charp, 0444);
module_param(s_put_pdev, charp, 0444);
module_param(s_cfg_get, charp, 0444);
module_param(s_psoc_create, charp, 0444);
module_param(s_pdev_create, charp, 0444);
module_param(s_psoc_destroy, charp, 0444);
module_param(s_pdev_destroy, charp, 0444);
module_param(s_is_dis_pdev, charp, 0444);

static unsigned int pdev_id;
module_param(pdev_id, uint, 0444);
static unsigned int flip = 1;
module_param(flip, uint, 0644);
MODULE_PARM_DESC(flip, "1=enable+init spectral (default), 0=read-only diagnostic");

static int st_before = -1, st_after = -1, st_rc_psoc = -1, st_rc_pdev = -1;
static int st_comp = -1, st_cfg = -1;
module_param(st_before, int, 0444);
module_param(st_after, int, 0444);
module_param(st_rc_psoc, int, 0444);
module_param(st_rc_pdev, int, 0444);
module_param(st_comp, int, 0444);
module_param(st_cfg, int, 0444);

typedef void *(*get_psoc_t)(u8, int);
typedef void  (*put_psoc_t)(void *, int);
typedef void *(*get_pdev_t)(void *, u8, int);
typedef void  (*put_pdev_t)(void *, int);
typedef void *(*cfg_get_t)(void *);
typedef int   (*handler_t)(void *, void *);
typedef bool  (*is_dis_t)(void *);

static get_psoc_t fn_get_psoc;
static put_psoc_t fn_put_psoc;
static get_pdev_t fn_get_pdev;
static put_pdev_t fn_put_pdev;
static cfg_get_t  fn_cfg_get;
static handler_t  fn_psoc_create, fn_pdev_create, fn_psoc_destroy, fn_pdev_destroy;
static is_dis_t   fn_is_dis_pdev;

static u8   saved_cfg812;
static bool did_init;     /* component was built, destroy on unload */
static bool did_cfg;      /* cfg[812] was changed, restore on unload */

static unsigned long parse_hex(const char *s)
{
	unsigned long v = 0;

	if (!s || kstrtoul(s, 16, &v))
		return 0;
	return v;
}

static __nocfi int rm12_sense_apply(bool do_init)
{
	void *psoc, *pdev, *cfg, **comp_slot;
	u8 *cfgp;
	int before;

	psoc = fn_get_psoc(0, 4);
	if (!psoc) { pr_err("rm12_wifi_sense: get_psoc NULL\n"); return -ENODEV; }
	pdev = fn_get_pdev(psoc, (u8)pdev_id, 4);
	if (!pdev) { pr_err("rm12_wifi_sense: get_pdev NULL\n"); fn_put_psoc(psoc, 4); return -ENODEV; }

	cfg = fn_cfg_get(psoc);
	comp_slot = (void **)((u8 *)psoc + PSOC_COMP_ARR + COMP_SPECTRAL * 8);
	cfgp = cfg ? ((u8 *)cfg + CFG_SPECTRAL_DISABLE_OFF) : NULL;
	before = fn_is_dis_pdev(pdev) ? 1 : 0;
	st_before = before;
	st_cfg = cfgp ? *cfgp : -1;
	pr_info("rm12_wifi_sense: psoc=%px pdev=%px cfg=%px cfg[812]=%d psoc[+12]=%u disabled=%d comp[0x13]=%px\n",
		psoc, pdev, cfg, st_cfg, *(u32 *)((u8 *)psoc + 12), before, *comp_slot);

	if (!do_init)
		goto out;

	if (!cfg) { pr_err("rm12_wifi_sense: cfg NULL; cannot enable\n"); fn_put_pdev(pdev, 4); fn_put_psoc(psoc, 4); return -ENODEV; }

	saved_cfg812 = *cfgp;
	WRITE_ONCE(*cfgp, 0);        /* clear ini spectral-disable source */
	did_cfg = true;

	st_rc_psoc = fn_psoc_create(psoc, NULL);
	pr_info("rm12_wifi_sense: psoc_obj_create -> %d, comp[0x13]=%px\n", st_rc_psoc, *comp_slot);
	if (st_rc_psoc != 0 || !*comp_slot) {
		pr_err("rm12_wifi_sense: psoc component not created (rc=%d); restoring cfg\n", st_rc_psoc);
		WRITE_ONCE(*cfgp, saved_cfg812);
		did_cfg = false;
		fn_put_pdev(pdev, 4); fn_put_psoc(psoc, 4);
		return -EIO;
	}
	did_init = true;    /* psoc comp exists: destroy on unload */

	st_rc_pdev = fn_pdev_create(pdev, NULL);
	st_after = fn_is_dis_pdev(pdev) ? 1 : 0;
	st_comp = (*comp_slot) ? 1 : 0;
	pr_info("rm12_wifi_sense: pdev_obj_create -> %d, disabled(after)=%d comp[0x13]=%px\n",
		st_rc_pdev, st_after, *comp_slot);
	pr_info("rm12_wifi_sense: spectral %s (reversible on unload)\n",
		(st_rc_pdev == 0 && st_after == 0) ? "ENABLED + component built" : "partially enabled (see rc)");

out:
	fn_put_pdev(pdev, 4);
	fn_put_psoc(psoc, 4);
	return 0;
}

static __nocfi void rm12_sense_teardown(void)
{
	void *psoc, *pdev;

	if (!did_init && !did_cfg)
		return;

	psoc = fn_get_psoc(0, 4);
	if (!psoc) { pr_err("rm12_wifi_sense: teardown: get_psoc NULL\n"); return; }
	pdev = fn_get_pdev(psoc, (u8)pdev_id, 4);

	if (did_init) {
		if (pdev && fn_pdev_destroy)
			pr_info("rm12_wifi_sense: pdev_obj_destroy -> %d\n", fn_pdev_destroy(pdev, NULL));
		if (fn_psoc_destroy)
			pr_info("rm12_wifi_sense: psoc_obj_destroy -> %d\n", fn_psoc_destroy(psoc, NULL));
		did_init = false;
	}
	if (did_cfg) {
		void *cfg = fn_cfg_get(psoc);

		if (cfg)
			WRITE_ONCE(*((u8 *)cfg + CFG_SPECTRAL_DISABLE_OFF), saved_cfg812);
		did_cfg = false;
	}
	if (pdev)
		fn_put_pdev(pdev, 4);
	fn_put_psoc(psoc, 4);
}

static int __init rm12_sense_init(void)
{
	fn_get_psoc     = (void *)parse_hex(s_get_psoc);
	fn_put_psoc     = (void *)parse_hex(s_put_psoc);
	fn_get_pdev     = (void *)parse_hex(s_get_pdev);
	fn_put_pdev     = (void *)parse_hex(s_put_pdev);
	fn_cfg_get      = (void *)parse_hex(s_cfg_get);
	fn_psoc_create  = (void *)parse_hex(s_psoc_create);
	fn_pdev_create  = (void *)parse_hex(s_pdev_create);
	fn_psoc_destroy = (void *)parse_hex(s_psoc_destroy);
	fn_pdev_destroy = (void *)parse_hex(s_pdev_destroy);
	fn_is_dis_pdev  = (void *)parse_hex(s_is_dis_pdev);

	if (!fn_get_psoc || !fn_put_psoc || !fn_get_pdev || !fn_put_pdev ||
	    !fn_cfg_get || !fn_psoc_create || !fn_pdev_create || !fn_is_dis_pdev) {
		pr_err("rm12_wifi_sense: missing required symbol address param\n");
		return -EINVAL;
	}

	return rm12_sense_apply(flip != 0);
}

static void __exit rm12_sense_exit(void)
{
	rm12_sense_teardown();
	pr_info("rm12_wifi_sense: unloaded\n");
}

module_init(rm12_sense_init);
module_exit(rm12_sense_exit);
