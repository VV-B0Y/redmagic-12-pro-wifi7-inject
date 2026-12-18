// SPDX-License-Identifier: GPL-2.0
/*
 * rm12_cfr_sink — register our own CFR egress sink on the stock
 * qca_cld3_fig_v2 driver, so captured CFR records become observable.
 *
 * Why this exists: on this build the driver's streamfs relay path is a
 * compiled-out stub (cfr_streamfs_write writes nothing), and the only live
 * egress is a consumer-registered callback pointer at *(pcfr + 872), which the
 * FullMAC stack never fills. tgt_cfr_info_send concatenates head+data+tail into
 * one staging buffer and, if that callback is non-NULL, delivers it via a
 * KCFI-checked
 *   blr *(pcfr+872)      with  x0=*(pcfr+864) u8, x1=*(pcfr+868) u32,
 *                              x2=buf, x3=len.
 * We install our own callback there — an asm trampoline carrying the exact KCFI
 * type id 0xcd76648b plus a BTI landing pad (rm12_cfr_sink_tramp.S) — and log
 * each record (header + a hex preview of the payload) to the kernel log, where
 * it is read back with dmesg. Egress uses only KMI-exported symbols (the GKI
 * build does not export misc_register / kvmalloc / copy_from_kernel_nofault).
 *
 * RAM-only and reversible: on unload we restore the original pointer (only if
 * it is still ours); a reboot wipes everything. RX-only — we never transmit.
 *
 * Ordering: load AFTER rm12_cfr_capture (which builds pcfr and wires the path),
 * and UNLOAD BEFORE it (pcfr must still be valid when we restore the pointer).
 * Stop the capture before unloading so no CFR events fire mid-teardown.
 *
 * params (hex symbol addresses, no 0x prefix) — same symbols as rm12_cfr_capture:
 *   s_get_psoc  = wlan_objmgr_get_psoc_by_id
 *   s_put_psoc  = wlan_objmgr_psoc_release_ref
 *   s_get_pdev  = wlan_objmgr_get_pdev_by_id
 *   s_put_pdev  = wlan_objmgr_pdev_release_ref
 *   s_pdev_comp = wlan_objmgr_pdev_get_comp_private_obj
 *   pdev_id (default 0)   force (default 0: refuse if a sink is already set)
 *   preview (bytes to hex-dump per record, default 128, max 512)
 *   log_every (log 1 of every N records after the first 8; default 1)
 * readback (0444): st_installed, st_saved_nonnull, st_rx, st_maxlen
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/errno.h>
#include <linux/printk.h>
#include <linux/delay.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("rm12");
MODULE_DESCRIPTION("Register a CFR egress sink and log records (RAM-only, reversible)");

#define COMP_CFR        0x1e
#define CFR_SINK_OFF    872     /* *(pcfr+872) = egress callback pointer (blr target) */

#define PREVIEW_MAX     512

/* the asm trampoline; we only ever take its address and store it at pcfr+872 */
extern const u8 rm12_cfr_sink_tramp[];

/* defined here, called only from the asm trampoline's tail branch */
void rm12_cfr_sink_record(unsigned long tag, unsigned long cookie,
			  const void *buf, unsigned long len);

static char *s_get_psoc, *s_put_psoc, *s_get_pdev, *s_put_pdev, *s_pdev_comp;
module_param(s_get_psoc, charp, 0444);
module_param(s_put_psoc, charp, 0444);
module_param(s_get_pdev, charp, 0444);
module_param(s_put_pdev, charp, 0444);
module_param(s_pdev_comp, charp, 0444);

static unsigned int pdev_id;
module_param(pdev_id, uint, 0444);
static unsigned int force;
module_param(force, uint, 0444);
MODULE_PARM_DESC(force, "1 = install even if a sink pointer is already set");
static unsigned int preview = 128;
module_param(preview, uint, 0644);
MODULE_PARM_DESC(preview, "bytes of each record to hex-dump (<=512)");
static unsigned int log_every = 1;
module_param(log_every, uint, 0644);

static int st_installed, st_saved_nonnull, st_rx, st_maxlen;
module_param(st_installed, int, 0444);
module_param(st_saved_nonnull, int, 0444);
module_param(st_rx, int, 0444);
module_param(st_maxlen, int, 0444);

typedef void *(*get_psoc_t)(u8, int);
typedef void  (*put_psoc_t)(void *, int);
typedef void *(*get_pdev_t)(void *, u8, int);
typedef void  (*put_pdev_t)(void *, int);
typedef void *(*comp_get_t)(void *, int);

static get_psoc_t fn_get_psoc;
static put_psoc_t fn_put_psoc;
static get_pdev_t fn_get_pdev;
static put_pdev_t fn_put_pdev;
static comp_get_t fn_pdev_comp;

static bool installed;
static unsigned long saved_cb;      /* original *(pcfr+872) to restore on unload */

/*
 * The CFR callback. Reached only via the asm trampoline's tail call, so the
 * driver's KCFI check already passed. May run in soft/hardirq (WMI/DBR)
 * context: printk is safe there; we neither sleep nor allocate. buf is the
 * driver's staging buffer, valid for the duration of the call.
 */
void rm12_cfr_sink_record(unsigned long tag, unsigned long cookie,
			  const void *buf, unsigned long len)
{
	int rx, n, cap;

	if (!READ_ONCE(installed))
		return;

	rx = READ_ONCE(st_rx) + 1;
	WRITE_ONCE(st_rx, rx);
	if ((int)len > READ_ONCE(st_maxlen))
		WRITE_ONCE(st_maxlen, (int)len);

	/* log the first few records in full detail, then 1 of every log_every */
	if (rx > 8 && log_every > 1 && (rx % log_every) != 0)
		return;

	cap = preview > PREVIEW_MAX ? PREVIEW_MAX : (int)preview;
	n = (len < (unsigned long)cap) ? (int)len : cap;

	pr_info("rm12_cfr_sink: rec #%d tag=0x%02lx cookie=0x%08lx len=%lu\n",
		rx, tag & 0xff, cookie & 0xffffffff, len);
	if (buf && n > 0)
		print_hex_dump(KERN_INFO, "cfr: ", DUMP_PREFIX_OFFSET,
			       16, 1, buf, n, false);
}

static unsigned long parse_hex(const char *s)
{
	unsigned long v = 0;

	if (!s || kstrtoul(s, 16, &v))
		return 0;
	return v;
}

/*
 * resolve pcfr = pdev CFR component; leaves no held refs.
 * __nocfi: these are indirect calls into the stock driver through pointers we
 * resolved from kallsyms. Under ARM64 KCFI the compiler would otherwise emit a
 * type-id check at each call site, and the driver's real type-ids do not match
 * our typedef'd pointer types -> brk -> panic. The driver addresses are trusted
 * (resolved from /proc/kallsyms), so we suppress the caller-side check here.
 */
static __nocfi void *resolve_pcfr(void)
{
	void *psoc, *pdev, *pcfr;

	psoc = fn_get_psoc(0, 4);
	if (!psoc)
		return NULL;
	pdev = fn_get_pdev(psoc, (u8)pdev_id, 4);
	if (!pdev) {
		fn_put_psoc(psoc, 4);
		return NULL;
	}
	pcfr = fn_pdev_comp(pdev, COMP_CFR);
	fn_put_pdev(pdev, 4);
	fn_put_psoc(psoc, 4);
	return pcfr;
}

static int __init sink_init(void)
{
	void *pcfr;
	unsigned long *slot;

	fn_get_psoc  = (void *)parse_hex(s_get_psoc);
	fn_put_psoc  = (void *)parse_hex(s_put_psoc);
	fn_get_pdev  = (void *)parse_hex(s_get_pdev);
	fn_put_pdev  = (void *)parse_hex(s_put_pdev);
	fn_pdev_comp = (void *)parse_hex(s_pdev_comp);
	if (!fn_get_psoc || !fn_put_psoc || !fn_get_pdev || !fn_put_pdev || !fn_pdev_comp) {
		pr_err("rm12_cfr_sink: missing required symbol address param\n");
		return -EINVAL;
	}

	pcfr = resolve_pcfr();
	if (!pcfr) {
		pr_err("rm12_cfr_sink: could not resolve pcfr (is rm12_cfr_capture loaded?)\n");
		return -ENODEV;
	}
	slot = (unsigned long *)((u8 *)pcfr + CFR_SINK_OFF);

	saved_cb = READ_ONCE(*slot);
	st_saved_nonnull = saved_cb ? 1 : 0;
	if (saved_cb && !force) {
		pr_err("rm12_cfr_sink: a sink is already set at pcfr+%d = 0x%lx; pass force=1 to override\n",
		       CFR_SINK_OFF, saved_cb);
		return -EBUSY;
	}

	st_rx = 0;
	st_maxlen = 0;
	WRITE_ONCE(installed, true);
	smp_wmb();
	WRITE_ONCE(*slot, (unsigned long)rm12_cfr_sink_tramp);
	st_installed = 1;

	pr_info("rm12_cfr_sink: installed sink at pcfr+%d (%px): saved=0x%lx -> tramp=0x%lx\n",
		CFR_SINK_OFF, slot, saved_cb, (unsigned long)rm12_cfr_sink_tramp);
	pr_info("rm12_cfr_sink: records logged to dmesg as 'rm12_cfr_sink: rec #..' + 'cfr:' hex preview\n");
	return 0;
}

static void __exit sink_exit(void)
{
	void *pcfr;
	unsigned long *slot, cur;

	WRITE_ONCE(installed, false);

	pcfr = resolve_pcfr();
	if (pcfr) {
		slot = (unsigned long *)((u8 *)pcfr + CFR_SINK_OFF);
		cur = READ_ONCE(*slot);
		if (cur == (unsigned long)rm12_cfr_sink_tramp) {
			WRITE_ONCE(*slot, saved_cb);
			pr_info("rm12_cfr_sink: restored pcfr+%d -> 0x%lx\n",
				CFR_SINK_OFF, saved_cb);
		} else {
			pr_warn("rm12_cfr_sink: pcfr+%d changed (0x%lx); NOT restoring\n",
				CFR_SINK_OFF, cur);
		}
	} else {
		pr_warn("rm12_cfr_sink: could not resolve pcfr at exit; NOT restoring (capture unloaded first?)\n");
	}

	/* let any in-flight callback that already passed the blr finish before the
	 * trampoline text is freed with the module */
	msleep(100);

	pr_info("rm12_cfr_sink: unloaded (rx=%d maxlen=%d)\n", st_rx, st_maxlen);
}

module_init(sink_init);
module_exit(sink_exit);
