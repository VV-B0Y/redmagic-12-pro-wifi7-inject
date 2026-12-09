/* spectral_start.c — send QCA SPECTRAL_SCAN_START (subcmd 154) and print the
 * result code. Proves whether the spectral feature gate is open: EPERM means
 * still gated; anything else means the gate is open.
 *
 * Build (in the Kali chroot, which has libnl):
 *   cc $(pkg-config --cflags libnl-3.0 libnl-genl-3.0) spectral_start.c \
 *      $(pkg-config --libs libnl-3.0 libnl-genl-3.0) -o spectral_start
 * Run: ./spectral_start [ifname]   (default wlan0)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <net/if.h>
#include <netlink/netlink.h>
#include <netlink/genl/genl.h>
#include <netlink/genl/ctrl.h>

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

#define QCA_OUI 0x001374
#define QCA_SUBCMD_SPECTRAL_SCAN_START 154
/* enum qca_wlan_vendor_attr_spectral_scan (from constants.md) */
#define ATTR_SPECTRAL_REQUEST_TYPE 23
#define ATTR_SPECTRAL_SCAN_MODE    25
#define REQ_SCAN_AND_CONFIG 0
#define SCAN_MODE_NORMAL    0

static int err_handler(struct sockaddr_nl *nla, struct nlmsgerr *err, void *arg)
{
	(void)nla;
	*(int *)arg = err->error;
	return NL_STOP;
}
static int finish_handler(struct nl_msg *msg, void *arg)
{
	(void)msg;
	*(int *)arg = 0;
	return NL_SKIP;
}
static int ack_handler(struct nl_msg *msg, void *arg)
{
	(void)msg;
	*(int *)arg = 0;
	return NL_STOP;
}

int main(int argc, char **argv)
{
	const char *ifname = (argc > 1) ? argv[1] : "wlan0";
	int ret = 1, err, fam, ifindex;
	struct nl_sock *sk;
	struct nl_msg *msg;
	struct nl_cb *cb;
	struct nlattr *vd;

	sk = nl_socket_alloc();
	if (!sk) { fprintf(stderr, "nl_socket_alloc failed\n"); return 2; }
	if (genl_connect(sk)) { fprintf(stderr, "genl_connect failed\n"); return 2; }
	fam = genl_ctrl_resolve(sk, "nl80211");
	if (fam < 0) { fprintf(stderr, "resolve nl80211 failed: %d\n", fam); return 2; }
	ifindex = if_nametoindex(ifname);
	if (!ifindex) { fprintf(stderr, "if_nametoindex(%s): %s\n", ifname, strerror(errno)); return 2; }
	printf("nl80211 fam=%d iface=%s ifindex=%d; sending SPECTRAL_SCAN_START (154)\n",
	       fam, ifname, ifindex);

	msg = nlmsg_alloc();
	if (!msg) { fprintf(stderr, "nlmsg_alloc failed\n"); return 2; }
	genlmsg_put(msg, 0, 0, fam, 0, 0, NL80211_CMD_VENDOR, 0);
	nla_put_u32(msg, NL80211_ATTR_IFINDEX, ifindex);
	nla_put_u32(msg, NL80211_ATTR_VENDOR_ID, QCA_OUI);
	nla_put_u32(msg, NL80211_ATTR_VENDOR_SUBCMD, QCA_SUBCMD_SPECTRAL_SCAN_START);
	vd = nla_nest_start(msg, NL80211_ATTR_VENDOR_DATA);
	nla_put_u32(msg, ATTR_SPECTRAL_REQUEST_TYPE, REQ_SCAN_AND_CONFIG);
	nla_put_u32(msg, ATTR_SPECTRAL_SCAN_MODE, SCAN_MODE_NORMAL);
	nla_nest_end(msg, vd);

	cb = nl_cb_alloc(NL_CB_DEFAULT);
	nl_cb_err(cb, NL_CB_CUSTOM, err_handler, &ret);
	nl_cb_set(cb, NL_CB_FINISH, NL_CB_CUSTOM, finish_handler, &ret);
	nl_cb_set(cb, NL_CB_ACK, NL_CB_CUSTOM, ack_handler, &ret);

	err = nl_send_auto(sk, msg);
	if (err < 0) { fprintf(stderr, "nl_send_auto: %d\n", err); nlmsg_free(msg); return 2; }
	while (ret > 0)
		nl_recvmsgs(sk, cb);

	printf("SPECTRAL_SCAN_START result = %d", ret);
	if (ret == 0)
		printf("  (SUCCESS - gate OPEN, scan accepted)\n");
	else
		printf("  (errno %d: %s)%s\n", -ret, strerror(-ret),
		       (ret == -EPERM) ? "  <-- STILL GATED (EPERM)" : "  <-- past the gate (non-EPERM)");

	nlmsg_free(msg);
	nl_cb_put(cb);
	nl_socket_free(sk);
	return (ret == 0) ? 0 : 1;
}
