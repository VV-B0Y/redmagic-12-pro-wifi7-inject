/* cfr_probe.c — passive QCA CFR capture probe (RX-only, no TX).
 *
 * Purpose: with the CFR feature-gate already opened and the capture path
 * brought up by the companion LKM (rm12_cfr_capture.ko), configure a PASSIVE
 * TA/RA (or ALL_PACKET) repetitive capture and listen on cld80211 multicast
 * for any CFR/CSI egress. Captures are computed on *received* PPDUs that match
 * the (match-any) TA/RA filter — no NDPA/NDP solicitation, no QoS-null, so the
 * host never transmits. HARD RULE: never set CFR_PEER_MAC_ADDR(1) +
 * PEER_CFR_ENABLE(2) + PEER_CFR_METHOD(5) — that is the solicited path and it
 * transmits.
 *
 * Transport: nl80211 NL80211_CMD_VENDOR, QCA OUI 0x001374, subcmd 173
 * (PEER_CFR_CAPTURE_CFG). Egress listener: cld80211 (family "cld80211")
 * multicast groups 28..33 (debugfs exposes no CFR relay node on this device).
 *
 * Build (in the on-device Kali chroot, which has libnl):
 *   cc $(pkg-config --cflags libnl-3.0 libnl-genl-3.0) cfr_probe.c \
 *      $(pkg-config --libs libnl-3.0 libnl-genl-3.0) -o cfr_probe
 * Run: ./cfr_probe [ifname] [capture_type] [seconds]
 *   ifname       default wlan0
 *   capture_type 3=TA_RA (default), 4=ALL_PACKET
 *   seconds      listen window, default 15
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <sys/select.h>
#include <net/if.h>

#include <netlink/netlink.h>
#include <netlink/genl/genl.h>
#include <netlink/genl/ctrl.h>
#include <netlink/socket.h>
#include <netlink/msg.h>
#include <netlink/attr.h>

#include <linux/nl80211.h>

/* fallbacks (stable nl80211 values) in case a header predates them */
#ifndef NL80211_CMD_VENDOR
#define NL80211_CMD_VENDOR 103
#endif
#ifndef NL80211_ATTR_IFINDEX
#define NL80211_ATTR_IFINDEX 3
#endif
#ifndef NL80211_ATTR_VENDOR_ID
#define NL80211_ATTR_VENDOR_ID 195
#endif
#ifndef NL80211_ATTR_VENDOR_SUBCMD
#define NL80211_ATTR_VENDOR_SUBCMD 196
#endif
#ifndef NL80211_ATTR_VENDOR_DATA
#define NL80211_ATTR_VENDOR_DATA 197
#endif

#define QCA_OUI                 0x001374
#define QCA_SUBCMD_PEER_CFR_CFG 173

/* enum qca_wlan_vendor_peer_cfr_capture_attr (constants.md / qca-vendor.h) */
enum {
	CFR_ATTR_INVALID                 = 0,
	CFR_ATTR_PEER_MAC_ADDR           = 1,  /* FORBIDDEN (solicited) */
	CFR_ATTR_PEER_CFR_ENABLE         = 2,  /* FORBIDDEN (solicited) */
	CFR_ATTR_PEER_CFR_BANDWIDTH      = 3,
	CFR_ATTR_PEER_CFR_PERIODICITY    = 4,
	CFR_ATTR_PEER_CFR_METHOD         = 5,  /* FORBIDDEN (solicited) */
	CFR_ATTR_PERIODIC_CAPTURE_ENABLE = 6,
	CFR_ATTR_PEER_CFR_VERSION        = 7,
	CFR_ATTR_ENABLE_GROUP_BITMAP     = 8,
	CFR_ATTR_PEER_CFR_DURATION       = 9,
	CFR_ATTR_PEER_CFR_INTERVAL       = 10,
	CFR_ATTR_PEER_CFR_CAPTURE_TYPE   = 11,
	CFR_ATTR_PEER_CFR_UL_MU_MASK     = 12,
	CFR_ATTR_FREEZE_TLV_DELAY_COUNT  = 13,
	CFR_ATTR_PEER_CFR_GROUP_TABLE    = 14,
	CFR_ATTR_GROUP_ENTRY             = 15,
	CFR_ATTR_GROUP_NUMBER            = 16,
	CFR_ATTR_GROUP_TA                = 17,
	CFR_ATTR_GROUP_RA                = 18,
	CFR_ATTR_GROUP_TA_MASK           = 19,
	CFR_ATTR_GROUP_RA_MASK           = 20,
	CFR_ATTR_GROUP_NSS               = 21,
	CFR_ATTR_GROUP_BW                = 22,
	CFR_ATTR_GROUP_MGMT_FILTER       = 23,
	CFR_ATTR_GROUP_CTRL_FILTER       = 24,
	CFR_ATTR_GROUP_DATA_FILTER       = 25,
};

/* qca_wlan_vendor_cfr_capture_type */
#define CFR_CAPTURE_TA_RA       3
#define CFR_CAPTURE_ALL_PACKET  4

/* group bandwidth bitmask: 1=20,2=40,4=80,8=160,16=80+80 (upstream); use "all" */
#define GROUP_BW_ALL            0x1f
/* group NSS bitmask: all spatial streams */
#define GROUP_NSS_ALL           0xff
/* data subtype filter: 0xffff = all data frames */
#define GROUP_DATA_FILTER_ALL   0xffff
#define GROUP_MGMT_FILTER_ALL   0xffff
#define GROUP_CTRL_FILTER_ALL   0xffff

/* cld80211 multicast groups (constants.md, family id 37) */
static const struct { int id; const char *name; } CLD_GROUPS[] = {
	{ 28, "fw_logs" }, { 29, "per_pkt_stats" }, { 30, "diag_events" },
	{ 31, "fatal_events" }, { 32, "oem_msgs" }, { 33, "opt_dp_logs" },
};

static void hexdump(const char *label, const unsigned char *d, size_t n)
{
	printf("[%s] %zu bytes:\n", label, n);
	for (size_t i = 0; i < n; i += 16) {
		printf("  %04zx: ", i);
		for (size_t j = 0; j < 16; j++)
			(i + j < n) ? printf("%02x ", d[i + j]) : printf("   ");
		printf(" ");
		for (size_t j = 0; j < 16 && i + j < n; j++) {
			unsigned char c = d[i + j];
			putchar((c >= 0x20 && c <= 0x7e) ? c : '.');
		}
		putchar('\n');
	}
}

/* ---- send side (modeled on the proven spectral_start.c pattern) ---- */
static int err_handler(struct sockaddr_nl *nla, struct nlmsgerr *err, void *arg)
{ (void)nla; *(int *)arg = err->error; return NL_STOP; }
static int finish_handler(struct nl_msg *msg, void *arg)
{ (void)msg; *(int *)arg = 0; return NL_SKIP; }
static int ack_handler(struct nl_msg *msg, void *arg)
{ (void)msg; *(int *)arg = 0; return NL_STOP; }

static int send_cfr_config(struct nl_sock *sk, int fam, int ifindex, int cap_type)
{
	struct nl_msg *msg;
	struct nl_cb *cb;
	struct nlattr *vd, *gt, *ge;
	unsigned char zero_mac[6] = { 0, 0, 0, 0, 0, 0 };
	int ret = 1, err;

	msg = nlmsg_alloc();
	if (!msg) { fprintf(stderr, "nlmsg_alloc failed\n"); return -ENOMEM; }

	genlmsg_put(msg, 0, 0, fam, 0, 0, NL80211_CMD_VENDOR, 0);
	nla_put_u32(msg, NL80211_ATTR_IFINDEX, ifindex);
	nla_put_u32(msg, NL80211_ATTR_VENDOR_ID, QCA_OUI);
	nla_put_u32(msg, NL80211_ATTR_VENDOR_SUBCMD, QCA_SUBCMD_PEER_CFR_CFG);

	vd = nla_nest_start(msg, NL80211_ATTR_VENDOR_DATA);
	/* PERIODIC_CFR_CAPTURE_ENABLE is NLA_FLAG (policy byte 0x06): presence =
	 * enabled, zero payload. Sending any data trips the kernel's FLAG check
	 * (attrlen>0 -> -ERANGE). CAPTURE_TYPE is NLA_U32 (validated <5). */
	nla_put_flag(msg, CFR_ATTR_PERIODIC_CAPTURE_ENABLE);
	nla_put_u32(msg, CFR_ATTR_PEER_CFR_CAPTURE_TYPE, (uint32_t)cap_type);

	/* one group entry, match-any TA+RA (RX-triggered, no solicitation) */
	gt = nla_nest_start(msg, CFR_ATTR_PEER_CFR_GROUP_TABLE);
	ge = nla_nest_start(msg, CFR_ATTR_GROUP_ENTRY);
	nla_put_u32(msg, CFR_ATTR_GROUP_NUMBER, 0);
	nla_put(msg, CFR_ATTR_GROUP_TA, 6, zero_mac);
	nla_put(msg, CFR_ATTR_GROUP_TA_MASK, 6, zero_mac);     /* 0 mask = match any */
	nla_put(msg, CFR_ATTR_GROUP_RA, 6, zero_mac);
	nla_put(msg, CFR_ATTR_GROUP_RA_MASK, 6, zero_mac);     /* 0 mask = match any */
	/* NSS/BW/filters omitted: the driver fills RCC defaults
	 * (target_if_cfr_default_ta_ra_config). Specifying them risks the kernel
	 * NLA range policy rejecting an over-wide mask with -ERANGE. */
	nla_nest_end(msg, ge);
	nla_nest_end(msg, gt);
	nla_nest_end(msg, vd);

	cb = nl_cb_alloc(NL_CB_DEFAULT);
	nl_cb_err(cb, NL_CB_CUSTOM, err_handler, &ret);
	nl_cb_set(cb, NL_CB_FINISH, NL_CB_CUSTOM, finish_handler, &ret);
	nl_cb_set(cb, NL_CB_ACK, NL_CB_CUSTOM, ack_handler, &ret);

	err = nl_send_auto(sk, msg);
	if (err < 0) {
		fprintf(stderr, "nl_send_auto: %d (%s)\n", err, nl_geterror(err));
		nlmsg_free(msg);
		nl_cb_put(cb);
		return err;
	}
	while (ret > 0)
		nl_recvmsgs(sk, cb);

	nlmsg_free(msg);
	nl_cb_put(cb);
	return ret;   /* 0 = ACK success; negative = -errno from the driver */
}

/* ---- listener side: cld80211 multicast ---- */
static int cld_valid_cb(struct nl_msg *msg, void *arg)
{
	(void)arg;
	struct nlmsghdr *nlh = nlmsg_hdr(msg);
	size_t len = nlmsg_datalen(nlh);
	const unsigned char *data = (const unsigned char *)nlmsg_data(nlh);
	printf("\n*** cld80211 message: nlmsg_type=%u len=%zu ***\n",
	       nlh->nlmsg_type, len);
	if (len)
		hexdump("cld80211-payload", data, len > 512 ? 512 : len);
	return NL_OK;
}

int main(int argc, char **argv)
{
	const char *ifname = (argc > 1) ? argv[1] : "wlan0";
	int cap_type       = (argc > 2) ? atoi(argv[2]) : CFR_CAPTURE_TA_RA;
	int seconds        = (argc > 3) ? atoi(argv[3]) : 15;
	int fam, cld_fam, ifindex, rc;
	struct nl_sock *sk, *cld;
	struct nl_cb *cb;
	time_t deadline;

	if (cap_type != CFR_CAPTURE_TA_RA && cap_type != CFR_CAPTURE_ALL_PACKET) {
		fprintf(stderr, "capture_type must be 3 (TA_RA) or 4 (ALL_PACKET)\n");
		return 2;
	}
	printf("=== QCA CFR passive probe (RX-only, no TX) ===\n");
	printf("iface=%s capture_type=%d (%s) listen=%ds\n\n", ifname, cap_type,
	       cap_type == CFR_CAPTURE_TA_RA ? "TA_RA" : "ALL_PACKET", seconds);

	/* ---- 1: send the passive CFR config over nl80211 ---- */
	sk = nl_socket_alloc();
	if (!sk || genl_connect(sk)) { fprintf(stderr, "nl80211 connect failed\n"); return 2; }
	fam = genl_ctrl_resolve(sk, "nl80211");
	if (fam < 0) { fprintf(stderr, "resolve nl80211: %d\n", fam); return 2; }
	ifindex = if_nametoindex(ifname);
	if (!ifindex) { fprintf(stderr, "if_nametoindex(%s): %s\n", ifname, strerror(errno)); return 2; }
	printf("nl80211 fam=%d ifindex=%d; sending PEER_CFR_CAPTURE_CFG (173, passive)\n",
	       fam, ifindex);

	rc = send_cfr_config(sk, fam, ifindex, cap_type);
	printf("CFR config result = %d", rc);
	if (rc == 0)            printf("  (ACK - config accepted; passive capture armed)\n");
	else if (rc == -EPERM) printf("  (-EPERM: feature still gated - is the LKM loaded?)\n");
	else if (rc == -EOPNOTSUPP) printf("  (-EOPNOTSUPP: subcmd not registered)\n");
	else if (rc == -EINVAL) printf("  (-EINVAL: attr layout/types rejected by policy)\n");
	else if (rc < 0)       printf("  (errno %d: %s)\n", -rc, strerror(-rc));
	else                   printf("\n");
	nl_socket_free(sk);

	/* ---- 2: listen on cld80211 for CFR/CSI egress ---- */
	printf("\n--- joining cld80211 multicast groups and listening ---\n");
	cld = nl_socket_alloc();
	if (!cld || genl_connect(cld)) { fprintf(stderr, "cld80211 connect failed\n"); return 2; }
	nl_socket_disable_seq_check(cld);        /* multicast messages carry seq 0 */
	cld_fam = genl_ctrl_resolve(cld, "cld80211");
	if (cld_fam < 0) { fprintf(stderr, "resolve cld80211: %d\n", cld_fam); nl_socket_free(cld); return 2; }
	printf("cld80211 fam=%d\n", cld_fam);

	for (size_t i = 0; i < sizeof(CLD_GROUPS)/sizeof(CLD_GROUPS[0]); i++) {
		if (nl_socket_add_membership(cld, CLD_GROUPS[i].id) < 0)
			fprintf(stderr, "  join group %d (%s): %s\n",
			        CLD_GROUPS[i].id, CLD_GROUPS[i].name, strerror(errno));
		else
			printf("  joined group %d (%s)\n", CLD_GROUPS[i].id, CLD_GROUPS[i].name);
	}

	cb = nl_cb_alloc(NL_CB_DEFAULT);
	nl_cb_set(cb, NL_CB_VALID, NL_CB_CUSTOM, cld_valid_cb, NULL);

	printf("\n--- polling ~%ds (send traffic near the device to generate RX PPDUs) ---\n", seconds);
	deadline = time(NULL) + seconds;
	int sfd = nl_socket_get_fd(cld);
	while (time(NULL) < deadline) {
		fd_set fds; struct timeval tv = { 1, 0 };
		FD_ZERO(&fds); FD_SET(sfd, &fds);
		int s = select(sfd + 1, &fds, NULL, NULL, &tv);
		if (s < 0) { if (errno == EINTR) continue; perror("select"); break; }
		if (s == 0) continue;
		nl_recvmsgs(cld, cb);
	}

	nl_cb_put(cb);
	nl_socket_free(cld);
	printf("\n=== probe finished ===\n");
	return (rc == 0) ? 0 : 1;
}
