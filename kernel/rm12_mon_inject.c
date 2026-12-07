#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/if_arp.h>
#include <linux/workqueue.h>
#include <linux/jiffies.h>
#include <linux/rtnetlink.h>
#include <linux/delay.h>
#include <linux/mutex.h>

static inline bool rm12_kptr_valid(const void *p)
{
	unsigned long a = (unsigned long)p;
	return a >= 0xffff000000000000UL && (a & 0x7UL) == 0 && !IS_ERR(p);
}

MODULE_LICENSE("GPL");
MODULE_AUTHOR("RM12");
MODULE_DESCRIPTION("RedMagic 12 Pro stock qca_cld3_fig_v2 hidden-STA monitor TX + auto-hop companion");

static unsigned int tx_freq = 2437;
static char *ifname = "wlan0";
module_param(ifname, charp, 0444);
static unsigned int hidden_vdev = 2;
module_param(hidden_vdev, uint, 0444);

static char *s_conparam;
static char *s_get_ctx;
static char *s_get_psoc;
static char *s_put_psoc;
static char *s_get_vdev;
static char *s_put_vdev;
static char *s_peer_ref;
static char *s_put_peer;
static char *s_nbuf_alloc;
static char *s_mgmt_tx;
static char *s_vdev_create;
static char *s_vdev_delete;
static char *s_vdev_start;
static char *s_vdev_stop;
static char *s_peer_create;
static char *s_peer_delete;
static char *s_get_wmi;
static char *s_vdev_up;
static char *s_get_op_freq;
static unsigned int tx_max_fps = 120;

module_param(s_conparam, charp, 0444);
module_param(s_get_ctx, charp, 0444);
module_param(s_get_psoc, charp, 0444);
module_param(s_put_psoc, charp, 0444);
module_param(s_get_vdev, charp, 0444);
module_param(s_put_vdev, charp, 0444);
module_param(s_peer_ref, charp, 0444);
module_param(s_put_peer, charp, 0444);
module_param(s_nbuf_alloc, charp, 0444);
module_param(s_mgmt_tx, charp, 0444);
module_param(s_vdev_create, charp, 0444);
module_param(s_vdev_delete, charp, 0444);
module_param(s_vdev_start, charp, 0444);
module_param(s_vdev_stop, charp, 0444);
module_param(s_peer_create, charp, 0444);
module_param(s_peer_delete, charp, 0444);
module_param(s_get_wmi, charp, 0444);
module_param(s_vdev_up, charp, 0444);
module_param(s_get_op_freq, charp, 0444);

struct rm12_rthdr {
	u8 it_version;
	u8 it_pad;
	__le16 it_len;
	__le32 it_present;
} __packed;

struct rm12_tx_send_params {
	u32 w0;
	u32 w1;
};

struct rm12_wmi_mgmt_params {
	void *tx_frame;
	u16 frm_len;
	u8 vdev_id;
	u8 tx_type;
	u16 chanfreq;
	u16 desc_id;
	void *pdata;
	u8 *macaddr;
	void *qdf_ctx;
	struct rm12_tx_send_params tx_param;
	bool tx_params_valid;
	u8 use_6mbps;
	u32 tx_flags;
	s8 peer_rssi;
	u8 mlo_link_agnostic;
	u8 band;
};

struct rm12_vdev_create_params {
	u8 vdev_id;
	bool vdev_stats_id_valid;
	u8 vdev_stats_id;
	u32 type;
	u32 subtype;
	u8 nss_2g;
	u8 nss_5g;
	u32 pdev_id;
	u32 mbssid_flags;
	u8 vdevid_trans;
	bool special_vdev_mode;
	u8 mlo_mac[6];
	u32 wfd_mode;
};

struct rm12_peer_create_params {
	const u8 *peer_addr;
	u32 peer_type;
	u32 vdev_id;
	bool mlo_enabled;
	bool mlo_bridge_peer;
};

struct rm12_vdev_stop_params {
	u8 vdev_id;
};

struct rm12_peer_delete_cmd_params {
	u8 vdev_id;
	u32 hw_link_id_bitmap;
};

struct rm12_wlan_ssid {
	u8 length;
	u8 ssid[32];
};

struct rm12_mlme_channel_param {
	u8 chan_id;
	u8 pwr;
	u32 mhz;
	u32 flags;
	u32 phy_mode;
	u32 cfreq1;
	u32 cfreq2;
	s8 maxpower;
	s8 minpower;
	s8 maxregpower;
	s8 regpower;
	u8 antennamax;
	u8 reg_class_id;
	u16 puncture_bitmap;
};

struct rm12_vdev_start_params {
	u8 vdev_id;
	u32 beacon_interval;
	u32 dtim_period;
	bool is_restart;
	u32 disable_hw_ack;
	bool hidden_ssid;
	bool pmf_enabled;
	struct rm12_wlan_ssid ssid;
	u32 num_noa_descriptors;
	u32 preferred_rx_streams;
	u32 preferred_tx_streams;
	u32 oper_rx_streams;
	u32 oper_tx_streams;
	u32 cac_duration_ms;
	u32 regdomain;
	u32 he_ops;
	u32 eht_ops;
	struct rm12_mlme_channel_param channel;
	u8 pad_rest[512];
};

struct rm12_vdev_up_params {
	u8 vdev_id;
	u16 assoc_id;
	u8 pad[64];
};

typedef u32 (*cds_get_conparam_t)(void);
typedef void *(*__cds_get_context_t)(int module_id, const char *func);
typedef void *(*wlan_objmgr_get_psoc_by_id_t)(u8 psoc_id, int dbg_id);
typedef void (*wlan_objmgr_psoc_release_ref_t)(void *psoc, int dbg_id);
typedef void *(*wlan_objmgr_get_vdev_t)(void *psoc, u8 vdev_id, int dbg_id);
typedef void (*wlan_objmgr_vdev_release_ref_t)(void *vdev, int dbg_id);
typedef int (*wlan_objmgr_peer_try_get_ref_t)(void *peer, int dbg_id);
typedef void (*wlan_objmgr_peer_release_ref_t)(void *peer, int dbg_id);
typedef struct sk_buff *(*__qdf_nbuf_alloc_t)(void *osdev, size_t size, int reserve, int align, int prio);
typedef int (*wlan_mgmt_txrx_mgmt_frame_tx_t)(void *peer, void *context,
					      struct sk_buff *buf,
					      void *tx_comp_cb,
					      void *tx_ota_cb,
					      int comp_id,
					      void *mgmt_tx_params);
typedef int (*wmi_vdev_create_t)(void *wmi, u8 mac[6], void *param);
typedef int (*wmi_vdev_delete_t)(void *wmi, u8 vdev_id);
typedef int (*wmi_vdev_start_t)(void *wmi, void *req);
typedef int (*wmi_vdev_stop_t)(void *wmi, void *params);
typedef int (*wmi_peer_create_t)(void *wmi, void *param);
typedef int (*wmi_peer_delete_t)(void *wmi, u8 peer_addr[6], void *param);
typedef void *(*lmac_get_wmi_unified_hdl_t)(void *psoc);
typedef int (*wmi_vdev_up_t)(void *wmi, u8 bssid[6], void *params);
typedef u32 (*wlan_get_operation_chan_freq_t)(void *vdev);

static cds_get_conparam_t fn_cds_get_conparam;
static __cds_get_context_t fn_cds_get_context;
static wlan_objmgr_get_psoc_by_id_t fn_get_psoc;
static wlan_objmgr_psoc_release_ref_t fn_put_psoc;
static wlan_objmgr_get_vdev_t fn_get_vdev;
static wlan_objmgr_vdev_release_ref_t fn_put_vdev;
static wlan_objmgr_peer_try_get_ref_t fn_peer_ref;
static wlan_objmgr_peer_release_ref_t fn_put_peer;
static __qdf_nbuf_alloc_t fn_nbuf_alloc;
static wlan_mgmt_txrx_mgmt_frame_tx_t fn_mgmt_tx;
static wmi_vdev_create_t fn_vdev_create;
static wmi_vdev_delete_t fn_vdev_delete;
static wmi_vdev_start_t fn_vdev_start;
static wmi_vdev_stop_t fn_vdev_stop;
static wmi_peer_create_t fn_peer_create;
static wmi_peer_delete_t fn_peer_delete;
static lmac_get_wmi_unified_hdl_t fn_get_wmi;
static wmi_vdev_up_t fn_vdev_up;
static wlan_get_operation_chan_freq_t fn_get_op_freq;

static struct net_device *hooked_dev;
static const struct net_device_ops *orig_ops;
static struct net_device_ops patched_ops;
static struct sk_buff_head tx_q;
static DEFINE_MUTEX(vdev_lock);
static bool unloading;
static bool paused;
static bool hidden_created;
static unsigned int active_freq;
static u8 hidden_mac[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x66 };
static unsigned long tx_ok_cnt;
static unsigned long tx_err_cnt;

static int rm12_get_tx_ok(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "%lu\n", READ_ONCE(tx_ok_cnt));
}

static int rm12_get_tx_err(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "%lu\n", READ_ONCE(tx_err_cnt));
}

static const struct kernel_param_ops rm12_ok_ops = { .get = rm12_get_tx_ok };
static const struct kernel_param_ops rm12_err_ops = { .get = rm12_get_tx_err };
module_param_cb(tx_ok, &rm12_ok_ops, NULL, 0444);
module_param_cb(tx_err, &rm12_err_ops, NULL, 0444);

static __nocfi void *rm12_get_wmi(void)
{
	void *psoc, *wmi = NULL;
	if (!fn_get_wmi)
		return NULL;
	psoc = fn_get_psoc(0, 4);
	if (!psoc)
		return NULL;
	wmi = fn_get_wmi(psoc);
	fn_put_psoc(psoc, 4);
	return wmi;
}

static __nocfi int rm12_start_and_up_vdev_locked(void *wmi, unsigned int freq, bool is_restart)
{
	struct rm12_vdev_start_params *vsp;
	struct rm12_vdev_up_params vup;
	int st;

	if (!freq)
		freq = 2437;

	vsp = kzalloc(sizeof(*vsp), GFP_KERNEL);
	if (!vsp)
		return -ENOMEM;

	vsp->vdev_id = hidden_vdev;
	vsp->is_restart = is_restart;
	vsp->channel.mhz = freq;
	vsp->channel.cfreq1 = freq;
	vsp->channel.chan_id = (freq >= 5000) ? ((freq - 5000) / 5) :
			       (freq == 2484 ? 14 : (freq - 2407) / 5);
	vsp->channel.phy_mode = (freq >= 5000) ? 0 : 1; /* WMI_HOST_MODE_11A (0) / WMI_HOST_MODE_11G (1) */
	vsp->channel.maxpower = 20;
	vsp->channel.regpower = 20;
	vsp->channel.maxregpower = 20;
	vsp->preferred_rx_streams = 2;
	vsp->preferred_tx_streams = 2;
	vsp->oper_rx_streams = 2;
	vsp->oper_tx_streams = 2;
	vsp->regdomain = 1;
	st = fn_vdev_start(wmi, vsp);
	kfree(vsp);

	if (st == 0 && fn_vdev_up) {
		msleep(20);
		memset(&vup, 0, sizeof(vup));
		vup.vdev_id = hidden_vdev;
		vup.assoc_id = 1;
		fn_vdev_up(wmi, hidden_mac, &vup);
	}
	if (st == 0)
		active_freq = freq;
	return st;
}

static __nocfi void rm12_create_hidden_sta_locked(void)
{
	void *wmi;
	struct rm12_vdev_create_params vcp;
	struct rm12_peer_create_params pcp;
	int st1, st2, st3;

	if (hidden_created || !fn_vdev_create || !fn_peer_create || !fn_vdev_start)
		return;

	wmi = rm12_get_wmi();
	if (!wmi)
		return;

	memset(&vcp, 0, sizeof(vcp));
	vcp.vdev_id = hidden_vdev;
	vcp.type = 2; /* WMI_VDEV_TYPE_STA */
	vcp.subtype = 0;
	vcp.nss_2g = 2;
	vcp.nss_5g = 2;
	vcp.pdev_id = 0;
	st1 = fn_vdev_create(wmi, hidden_mac, &vcp);

	memset(&pcp, 0, sizeof(pcp));
	pcp.peer_addr = hidden_mac;
	pcp.peer_type = 0;
	pcp.vdev_id = hidden_vdev;
	st2 = fn_peer_create(wmi, &pcp);

	st3 = rm12_start_and_up_vdev_locked(wmi, tx_freq, false);
	if (st1 == 0)
		hidden_created = true;

	pr_info("rm12_mon_inject: hidden STA vdev=%u create=%d peer=%d start=%d freq=%u\n",
		hidden_vdev, st1, st2, st3, active_freq);
}

static __nocfi void rm12_destroy_hidden_sta_locked(void)
{
	void *wmi;
	struct rm12_vdev_stop_params stopp;
	struct rm12_peer_delete_cmd_params delp;

	if (!hidden_created)
		return;
	wmi = rm12_get_wmi();
	if (wmi) {
		memset(&stopp, 0, sizeof(stopp));
		stopp.vdev_id = hidden_vdev;
		if (fn_vdev_stop)
			fn_vdev_stop(wmi, &stopp);
		msleep(20);
		memset(&delp, 0, sizeof(delp));
		delp.vdev_id = hidden_vdev;
		if (fn_peer_delete)
			fn_peer_delete(wmi, hidden_mac, &delp);
		if (fn_vdev_delete)
			fn_vdev_delete(wmi, hidden_vdev);
	}
	hidden_created = false;
	active_freq = 0;
}

static int rm12_set_tx_max_fps(const char *val, const struct kernel_param *kp)
{
	unsigned int v = 0;
	int ret = kstrtouint(val, 10, &v);
	if (ret)
		return ret;
	if (v < 1 || v > 500)
		return -EINVAL;
	WRITE_ONCE(tx_max_fps, v);
	return 0;
}

static int rm12_get_tx_max_fps(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "%u\n", READ_ONCE(tx_max_fps));
}

static const struct kernel_param_ops rm12_fps_ops = {
	.set = rm12_set_tx_max_fps,
	.get = rm12_get_tx_max_fps,
};
module_param_cb(tx_max_fps, &rm12_fps_ops, &tx_max_fps, 0644);

static int rm12_set_tx_freq(const char *val, const struct kernel_param *kp)
{
	unsigned int new_freq = 0;
	int ret = kstrtouint(val, 10, &new_freq);
	if (ret)
		return ret;
	if (new_freq < 2412 || new_freq > 7125)
		return -EINVAL;
	WRITE_ONCE(tx_freq, new_freq);
	return 0;
}

static int rm12_get_tx_freq(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "%u\n", READ_ONCE(tx_freq));
}

static const struct kernel_param_ops rm12_freq_ops = {
	.set = rm12_set_tx_freq,
	.get = rm12_get_tx_freq,
};
module_param_cb(tx_freq, &rm12_freq_ops, &tx_freq, 0644);

static __nocfi void rm12_tx_worker(struct work_struct *work)
{
	struct sk_buff *skb;

	while (!unloading && !paused && (skb = skb_dequeue(&tx_q)) != NULL) {
		void *psoc = NULL;
		void *peer = NULL;
		void *qdf_ctx = NULL;
		struct sk_buff *nbuf = NULL;
		struct rm12_wmi_mgmt_params mp;
		u16 frm_len = skb->len;
		u16 freq;
		int st;

		mutex_lock(&vdev_lock);
		if (unloading || paused || !hidden_created ||
		    fn_cds_get_conparam() != 4 || !hooked_dev ||
		    !netif_running(hooked_dev)) {
			mutex_unlock(&vdev_lock);
			dev_kfree_skb_any(skb);
			continue;
		}

		freq = READ_ONCE(tx_freq);
		psoc = fn_get_psoc(0, 4);
		if (!psoc) {
			tx_err_cnt++;
			mutex_unlock(&vdev_lock);
			dev_kfree_skb_any(skb);
			continue;
		}

		{
			void *vdev = fn_get_vdev(psoc, 0, 4);
			if (vdev) {
				void *sp = *(void **)((u8 *)vdev + 200);
				if (fn_get_op_freq) {
					u32 live = fn_get_op_freq(vdev);
					if (live >= 2412 && live <= 7125) {
						freq = (u16)live;
						WRITE_ONCE(tx_freq, freq);
					}
				}
				if (rm12_kptr_valid(sp) &&
				    fn_peer_ref(sp, 4) == 0)
					peer = sp;
				fn_put_vdev(vdev, 4);
			}
		}
		if (!peer) {
			tx_err_cnt++;
			fn_put_psoc(psoc, 4);
			mutex_unlock(&vdev_lock);
			dev_kfree_skb_any(skb);
			continue;
		}

		qdf_ctx = fn_cds_get_context(64, __func__);
		nbuf = fn_nbuf_alloc(NULL, frm_len + 64, 32, 4, 0);
		if (!nbuf) {
			tx_err_cnt++;
			fn_put_peer(peer, 4);
			fn_put_psoc(psoc, 4);
			mutex_unlock(&vdev_lock);
			dev_kfree_skb_any(skb);
			continue;
		}

		memcpy(skb_put(nbuf, frm_len), skb->data, frm_len);

		memset(&mp, 0, sizeof(mp));
		mp.tx_frame = nbuf;
		mp.frm_len = frm_len;
		mp.vdev_id = hidden_vdev;
		mp.tx_type = 2;
		mp.chanfreq = freq;
		mp.pdata = nbuf->data;
		mp.qdf_ctx = qdf_ctx;
		if (freq >= 4900)
			mp.use_6mbps = 1;

		st = fn_mgmt_tx(peer, NULL, nbuf, NULL, NULL, 0, &mp);
		if (st != 0) {
			tx_err_cnt++;
			dev_kfree_skb_any(nbuf);
		} else {
			tx_ok_cnt++;
		}

		fn_put_peer(peer, 4);
		fn_put_psoc(psoc, 4);
		mutex_unlock(&vdev_lock);
		dev_kfree_skb_any(skb);
	}
}

static DECLARE_WORK(rm12_tx_work, rm12_tx_worker);

static __nocfi int rm12_mon_stop(struct net_device *dev)
{
	int ret = 0;

	/* Drain TX work and destroy hidden STA vdev BEFORE stock driver tears down vdev 0 */
	WRITE_ONCE(paused, true);
	cancel_work_sync(&rm12_tx_work);
	skb_queue_purge(&tx_q);

	mutex_lock(&vdev_lock);
	msleep(60); /* allow in-flight WMI TX completions to finish before vdev 0 peer teardown */
	rm12_destroy_hidden_sta_locked();
	mutex_unlock(&vdev_lock);

	if (orig_ops && orig_ops->ndo_stop)
		ret = orig_ops->ndo_stop(dev);
	return ret;
}

static __nocfi int rm12_mon_open(struct net_device *dev)
{
	int ret = 0;

	if (orig_ops && orig_ops->ndo_open)
		ret = orig_ops->ndo_open(dev);

	if (ret == 0 && !unloading && fn_cds_get_conparam() == 4 &&
	    dev->type == ARPHRD_IEEE80211_RADIOTAP) {
		netif_carrier_on(dev);
		netif_tx_start_all_queues(dev);
		mutex_lock(&vdev_lock);
		rm12_create_hidden_sta_locked();
		WRITE_ONCE(paused, false);
		mutex_unlock(&vdev_lock);
	}
	return ret;
}

static __nocfi netdev_tx_t rm12_mon_xmit(struct sk_buff *skb,
					 struct net_device *dev)
{
	struct rm12_rthdr *rthdr;
	u16 rt_len;
	static unsigned long last_sec;
	static unsigned int tx_cnt;
	unsigned long now = jiffies;

	if (!skb)
		return NETDEV_TX_OK;

	if (unloading || READ_ONCE(paused) ||
	    dev->type != ARPHRD_IEEE80211_RADIOTAP) {
		if (orig_ops && orig_ops->ndo_start_xmit)
			return orig_ops->ndo_start_xmit(skb, dev);
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	/* Pool-safe rate limit: tunable via tx_max_fps (default 120), queue max 64 */
	if (time_after(now, last_sec + HZ)) {
		last_sec = now;
		tx_cnt = 0;
	}
	if (++tx_cnt > READ_ONCE(tx_max_fps) || skb_queue_len(&tx_q) >= 64) {
		dev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	if (skb->len < sizeof(*rthdr)) {
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	rthdr = (struct rm12_rthdr *)skb->data;
	if (rthdr->it_version != 0) {
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}
	rt_len = le16_to_cpu(rthdr->it_len);
	if (rt_len < sizeof(*rthdr) || skb->len <= rt_len + 10) {
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	skb_pull(skb, rt_len);
	dev->stats.tx_packets++;
	dev->stats.tx_bytes += skb->len;
	skb_queue_tail(&tx_q, skb);
	schedule_work(&rm12_tx_work);
	return NETDEV_TX_OK;
}

static unsigned long parse_hex(const char *s)
{
	unsigned long v = 0;
	if (!s || kstrtoul(s, 16, &v))
		return 0;
	return v;
}

static __nocfi int rm12_verify_self_peer(void)
{
	void *psoc, *vdev, *sp;
	bool ok = true;

	if (fn_cds_get_conparam() != 4)
		return 0;

	psoc = fn_get_psoc(0, 4);
	if (!psoc)
		return 0;

	vdev = fn_get_vdev(psoc, 0, 4);
	if (vdev) {
		sp = *(void **)((u8 *)vdev + 200);
		ok = rm12_kptr_valid(sp);
		if (ok && fn_get_op_freq) {
			u32 live = fn_get_op_freq(vdev);
			if (live >= 2412 && live <= 7125)
				WRITE_ONCE(tx_freq, live);
		}
		fn_put_vdev(vdev, 4);
	}
	fn_put_psoc(psoc, 4);

	if (!ok) {
		pr_err("rm12_mon_inject: self_peer offset 200 sanity check failed (driver OTA?); aborting\n");
		return -EFAULT;
	}
	return 0;
}

static int __init rm12_mon_inject_init(void)
{
	struct net_device *dev;

	fn_cds_get_conparam = (void *)parse_hex(s_conparam);
	fn_cds_get_context = (void *)parse_hex(s_get_ctx);
	fn_get_psoc = (void *)parse_hex(s_get_psoc);
	fn_put_psoc = (void *)parse_hex(s_put_psoc);
	fn_get_vdev = (void *)parse_hex(s_get_vdev);
	fn_put_vdev = (void *)parse_hex(s_put_vdev);
	fn_peer_ref = (void *)parse_hex(s_peer_ref);
	fn_put_peer = (void *)parse_hex(s_put_peer);
	fn_nbuf_alloc = (void *)parse_hex(s_nbuf_alloc);
	fn_mgmt_tx = (void *)parse_hex(s_mgmt_tx);
	fn_vdev_create = (void *)parse_hex(s_vdev_create);
	fn_vdev_delete = (void *)parse_hex(s_vdev_delete);
	fn_vdev_start = (void *)parse_hex(s_vdev_start);
	fn_vdev_stop = (void *)parse_hex(s_vdev_stop);
	fn_peer_create = (void *)parse_hex(s_peer_create);
	fn_peer_delete = (void *)parse_hex(s_peer_delete);
	fn_get_wmi = (void *)parse_hex(s_get_wmi);
	fn_vdev_up = (void *)parse_hex(s_vdev_up);
	fn_get_op_freq = (void *)parse_hex(s_get_op_freq);

	if (!fn_cds_get_conparam || !fn_cds_get_context || !fn_get_psoc ||
	    !fn_put_psoc || !fn_get_vdev || !fn_put_vdev || !fn_peer_ref ||
	    !fn_put_peer || !fn_nbuf_alloc || !fn_mgmt_tx) {
		pr_err("rm12_mon_inject: missing symbol address param\n");
		return -EINVAL;
	}

	if (rm12_verify_self_peer() != 0)
		return -EFAULT;

	skb_queue_head_init(&tx_q);

	rtnl_lock();
	for_each_netdev(&init_net, dev) {
		if (strcmp(dev->name, ifname) == 0) {
			hooked_dev = dev;
			break;
		}
	}
	if (!hooked_dev) {
		rtnl_unlock();
		pr_err("rm12_mon_inject: %s not found\n", ifname);
		return -ENODEV;
	}

	orig_ops = hooked_dev->netdev_ops;
	patched_ops = *orig_ops;
	patched_ops.ndo_start_xmit = rm12_mon_xmit;
	patched_ops.ndo_stop = rm12_mon_stop;
	patched_ops.ndo_open = rm12_mon_open;
	hooked_dev->netdev_ops = &patched_ops;
	if (hooked_dev->type == ARPHRD_IEEE80211_RADIOTAP) {
		netif_carrier_on(hooked_dev);
		netif_tx_start_all_queues(hooked_dev);
	}
	rtnl_unlock();

	mutex_lock(&vdev_lock);
	rm12_create_hidden_sta_locked();
	mutex_unlock(&vdev_lock);
	msleep(30);

	pr_info("rm12_mon_inject: hooked %s (auto-hop + safe stop/open, hidden_vdev=%u freq=%u)\n",
		ifname, hidden_vdev, active_freq);
	return 0;
}

static void __exit rm12_mon_inject_exit(void)
{
	struct net_device *dev;

	WRITE_ONCE(unloading, true);
	WRITE_ONCE(paused, true);
	rtnl_lock();
	for_each_netdev(&init_net, dev) {
		if (dev == hooked_dev && dev->netdev_ops == &patched_ops && orig_ops) {
			dev->netdev_ops = orig_ops;
			break;
		}
	}
	rtnl_unlock();
	cancel_work_sync(&rm12_tx_work);
	skb_queue_purge(&tx_q);
	mutex_lock(&vdev_lock);
	msleep(60);
	rm12_destroy_hidden_sta_locked();
	mutex_unlock(&vdev_lock);
	pr_info("rm12_mon_inject: unloaded (tx_ok=%lu tx_err=%lu)\n",
		tx_ok_cnt, tx_err_cnt);
}

module_init(rm12_mon_inject_init);
module_exit(rm12_mon_inject_exit);
