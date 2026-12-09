// SPDX-License-Identifier: GPL-2.0
/*
 * rm12_wifi_sense — clear the stock qca_cld3_fig_v2 driver's Wi-Fi spectral
 * "feature-disable" gate so SPECTRAL_SCAN_START stops returning EPERM.
 *
 * Companion LKM, RAM-only, reversible. It does NOT replace or reload the
 * vendor driver: it resolves driver symbols (addresses passed as hex charp
 * module params, from /proc/kallsyms) and flips data bits in the live
 * objmgr pdev/psoc.
 *
 * RE of qca_cld3_fig_v2.ko (BuildID 2bd30ad0…), see
 * docs/superpowers/specs/2026-12-09-m1-constants.md:
 *   The gate ucfg_spectral_control() calls
 *   wlan_spectral_is_feature_disabled_pdev(pdev), which returns disabled=1
 *   iff (u32 at pdev+0x10) & 0x1F0 == 0x1F0  (a per-mode disable bitmap
 *   latched at pdev-spectral init). The ini source bit is psoc+0x1E bit7
 *   (what _psoc/_ini read).  => clear pdev+0x10 bits 0x1F0 to open the gate;
 *   also clear psoc+0x1E bit7 so the ini source agrees.
 *
 * Safety: uses the driver's OWN wlan_spectral_is_feature_disabled_pdev() as
 * an oracle — read the gate before, flip, read after; if the flip does not
 * clear it (wrong offset / OTA drift) the original bytes are restored and
 * init fails. Originals are restored on unload.
 *
 * params (hex symbol addresses, no 0x prefix needed):
 *   s_get_psoc    = wlan_objmgr_get_psoc_by_id
 *   s_put_psoc    = wlan_objmgr_psoc_release_ref
 *   s_get_pdev    = wlan_objmgr_get_pdev_by_id
 *   s_put_pdev    = wlan_objmgr_pdev_release_ref
 *   s_is_dis_pdev = wlan_spectral_is_feature_disabled_pdev  (gate oracle)
 *   s_is_dis_psoc = wlan_spectral_is_feature_disabled_psoc  (optional)
 *   pdev_id       = objmgr pdev id (default 0)
 *   flip          = 1 to clear the gate (default), 0 for a read-only probe
 * readback params (0444): st_before, st_after (-1 = not run)
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/errno.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("rm12");
MODULE_DESCRIPTION("Clear the stock Wi-Fi driver's spectral feature-disable gate (RAM-only, reversible)");

/* gate: (u32 at pdev+0x10) & 0x1F0 == 0x1F0 => disabled */
#define PDEV_GATE_OFF   0x10
#define PDEV_GATE_MASK  0x1F0u
/* ini source: bit7 of byte at psoc+0x1E */
#define PSOC_DIS_OFF    0x1E
#define PSOC_DIS_BIT    0x80

static char *s_get_psoc, *s_put_psoc, *s_get_pdev, *s_put_pdev;
static char *s_is_dis_pdev, *s_is_dis_psoc;
module_param(s_get_psoc, charp, 0444);
module_param(s_put_psoc, charp, 0444);
module_param(s_get_pdev, charp, 0444);
module_param(s_put_pdev, charp, 0444);
module_param(s_is_dis_pdev, charp, 0444);
module_param(s_is_dis_psoc, charp, 0444);

static unsigned int pdev_id;
module_param(pdev_id, uint, 0444);

static unsigned int flip = 1;
module_param(flip, uint, 0644);
MODULE_PARM_DESC(flip, "1=clear the spectral disable gate (default), 0=read-only probe");

static int st_before = -1;
static int st_after = -1;
module_param(st_before, int, 0444);
module_param(st_after, int, 0444);

typedef void *(*get_psoc_t)(u8 psoc_id, int dbg_id);
typedef void  (*put_psoc_t)(void *psoc, int dbg_id);
typedef void *(*get_pdev_t)(void *psoc, u8 pdev_id, int dbg_id);
typedef void  (*put_pdev_t)(void *pdev, int dbg_id);
typedef bool  (*is_dis_t)(void *obj);

static get_psoc_t fn_get_psoc;
static put_psoc_t fn_put_psoc;
static get_pdev_t fn_get_pdev;
static put_pdev_t fn_put_pdev;
static is_dis_t   fn_is_dis_pdev;
static is_dis_t   fn_is_dis_psoc;

static u32  saved_pdev_word;
static bool did_flip_pdev;
static u8   saved_psoc_byte;
static bool did_flip_psoc;

static unsigned long parse_hex(const char *s)
{
	unsigned long v = 0;

	if (!s || kstrtoul(s, 16, &v))
		return 0;
	return v;
}

static __nocfi int rm12_sense_apply(bool do_flip)
{
	void *psoc, *pdev;
	u32 *gatep;
	u8 *srcp;
	int before, after;

	psoc = fn_get_psoc(0, 4);
	if (!psoc) {
		pr_err("rm12_wifi_sense: get_psoc returned NULL\n");
		return -ENODEV;
	}
	pdev = fn_get_pdev(psoc, (u8)pdev_id, 4);
	if (!pdev) {
		pr_err("rm12_wifi_sense: get_pdev(id=%u) returned NULL\n", pdev_id);
		fn_put_psoc(psoc, 4);
		return -ENODEV;
	}

	gatep = (u32 *)((u8 *)pdev + PDEV_GATE_OFF);
	srcp  = (u8 *)psoc + PSOC_DIS_OFF;
	before = fn_is_dis_pdev(pdev) ? 1 : 0;
	st_before = before;
	pr_info("rm12_wifi_sense: pdev=%px word[0x10]=0x%08x (mask 0x1F0) psoc=%px byte[0x1E]=0x%02x disabled(before)=%d\n",
		pdev, *gatep, psoc, *srcp, before);

	if (!do_flip)
		goto out_put;

	if (before != 1) {
		pr_warn("rm12_wifi_sense: gate not reported disabled (before=%d); NOT writing (offset/OTA mismatch?)\n",
			before);
		fn_put_pdev(pdev, 4);
		fn_put_psoc(psoc, 4);
		return -EPERM;
	}

	saved_pdev_word = *gatep;
	WRITE_ONCE(*gatep, saved_pdev_word & ~PDEV_GATE_MASK);
	did_flip_pdev = true;

	if (fn_is_dis_psoc) {
		saved_psoc_byte = *srcp;
		WRITE_ONCE(*srcp, (u8)(saved_psoc_byte & ~PSOC_DIS_BIT));
		did_flip_psoc = true;
	}

	after = fn_is_dis_pdev(pdev) ? 1 : 0;
	st_after = after;
	pr_info("rm12_wifi_sense: cleared -> word[0x10]=0x%08x byte[0x1E]=0x%02x disabled(after)=%d\n",
		*gatep, *srcp, after);

	if (after != 0) {
		pr_err("rm12_wifi_sense: flip did NOT clear the gate (after=%d); restoring and aborting\n",
		       after);
		WRITE_ONCE(*gatep, saved_pdev_word);
		did_flip_pdev = false;
		if (did_flip_psoc) {
			WRITE_ONCE(*srcp, saved_psoc_byte);
			did_flip_psoc = false;
		}
		fn_put_pdev(pdev, 4);
		fn_put_psoc(psoc, 4);
		return -EIO;
	}

	pr_info("rm12_wifi_sense: spectral gate CLEARED (reversible on unload)\n");

out_put:
	fn_put_pdev(pdev, 4);
	fn_put_psoc(psoc, 4);
	return 0;
}

static __nocfi void rm12_sense_restore(void)
{
	void *psoc, *pdev;

	if (!did_flip_pdev && !did_flip_psoc)
		return;

	psoc = fn_get_psoc(0, 4);
	if (!psoc) {
		pr_err("rm12_wifi_sense: restore: get_psoc NULL; gate left OPEN\n");
		return;
	}
	pdev = fn_get_pdev(psoc, (u8)pdev_id, 4);
	if (!pdev) {
		pr_err("rm12_wifi_sense: restore: get_pdev NULL; gate left OPEN\n");
		fn_put_psoc(psoc, 4);
		return;
	}

	if (did_flip_pdev) {
		WRITE_ONCE(*(u32 *)((u8 *)pdev + PDEV_GATE_OFF), saved_pdev_word);
		did_flip_pdev = false;
	}
	if (did_flip_psoc) {
		WRITE_ONCE(*((u8 *)psoc + PSOC_DIS_OFF), saved_psoc_byte);
		did_flip_psoc = false;
	}
	pr_info("rm12_wifi_sense: restored word[0x10]=0x%08x disabled=%d\n",
		*(u32 *)((u8 *)pdev + PDEV_GATE_OFF), fn_is_dis_pdev(pdev) ? 1 : 0);
	fn_put_pdev(pdev, 4);
	fn_put_psoc(psoc, 4);
}

static int __init rm12_sense_init(void)
{
	fn_get_psoc    = (void *)parse_hex(s_get_psoc);
	fn_put_psoc    = (void *)parse_hex(s_put_psoc);
	fn_get_pdev    = (void *)parse_hex(s_get_pdev);
	fn_put_pdev    = (void *)parse_hex(s_put_pdev);
	fn_is_dis_pdev = (void *)parse_hex(s_is_dis_pdev);
	fn_is_dis_psoc = (void *)parse_hex(s_is_dis_psoc);

	if (!fn_get_psoc || !fn_put_psoc || !fn_get_pdev || !fn_put_pdev ||
	    !fn_is_dis_pdev) {
		pr_err("rm12_wifi_sense: missing required symbol address param\n");
		return -EINVAL;
	}

	return rm12_sense_apply(flip != 0);
}

static void __exit rm12_sense_exit(void)
{
	rm12_sense_restore();
	pr_info("rm12_wifi_sense: unloaded\n");
}

module_init(rm12_sense_init);
module_exit(rm12_sense_exit);
