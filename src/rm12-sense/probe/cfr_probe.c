/* cfr_probe.c — passive QCA CFR capture probe (RX-only, no TX).
   Purpose: test whether QCA CFR capture is feature-gated without transmitting.
   Uses libnl (libnl-3 + libnl-genl-3) to send NL80211_CMD_VENDOR with
   PEER_CFR_CAPTURE_CFG (subcmd 173) and a PASSIVE group capture entry.
   Then joins cld80211 multicast groups and polls for ~10s, hexdumping any payload.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <libgenl.h>
#include <linux/genl.h>
#include <netlink/netlink.h>
#include <netlink/genl/ctrl.h>
#include <netlink/genl/mh.h>
#include <netlink/msg.h>
#include <netlink/attr.h>
#include <netlink/socket.h>

/* From docs/superpowers/specs/2026-12-09-m1-constants.md */
#define QCA_VENDOR_ID        0x001374
#define PEER_CFR_CAPTURE_CFG 173

/* enum qca_wlan_vendor_peer_cfr_capture_attr */
enum cfr_attr {
    CFR_ATTR_INVALID            = 0,
    CFR_ATTR_PEER_MAC_ADDR      = 1,
    CFR_ATTR_PEER_CFR_ENABLE    = 2,
    CFR_ATTR_PEER_CFR_BANDWIDTH = 3,
    CFR_ATTR_PEER_CFR_PERIODICITY = 4,
    CFR_ATTR_PEER_CFR_METHOD   = 5,
    CFR_ATTR_PERIODIC_CFR_CAPTURE_ENABLE = 6,
    CFR_ATTR_PEER_CFR_VERSION  = 7,
    CFR_ATTR_PEER_CFR_ENABLE_GROUP_BITMAP = 8,
    CFR_ATTR_PEER_CFR_DURATION = 9,
    CFR_ATTR_PEER_CFR_INTERVAL = 10,
    CFR_ATTR_PEER_CFR_CAPTURE_TYPE = 11,
    CFR_ATTR_PEER_CFR_UL_MU_MASK = 12,
    CFR_ATTR_PEER_CFR_FREEZE_TLV_DELAY_COUNT = 13,
    CFR_ATTR_PEER_CFR_GROUP_TABLE = 14,
    CFR_ATTR_GROUP_ENTRY        = 15,
    CFR_ATTR_GROUP_NUMBER       = 16,
    CFR_ATTR_GROUP_TA           = 17,
    CFR_ATTR_GROUP_RA           = 18,
    CFR_ATTR_GROUP_TA_MASK      = 19,
    CFR_ATTR_GROUP_RA_MASK      = 20,
    CFR_ATTR_GROUP_NSS          = 21,
    CFR_ATTR_GROUP_BW           = 22,
    CFR_ATTR_GROUP_MGMT_FILTER  = 23,
    CFR_ATTR_GROUP_CTRL_FILTER  = 24,
    CFR_ATTR_GROUP_DATA_FILTER  = 25,
};

/* qca_wlan_vendor_cfr_capture_type */
enum cfr_capture_type {
    CFR_CAPTURE_DIRECT_FTM      = 0,
    CFR_CAPTURE_ALL_FTM_ACK     = 1,
    CFR_CAPTURE_DIRECT_NDPA_NDP = 2,
    CFR_CAPTURE_TA_RA           = 3,
    CFR_CAPTURE_ALL_PACKET      = 4,
    CFR_CAPTURE_NDPA_NDP_ALL    = 5,
};

/* Group bandwidth values: 0=disabled,2=20,4=40,8=80,16=160,32=80+80 */
#define GROUP_BW_FULL            8   /* 80 MHz */

/* Group NSS values: per-CSI-stream mask; "all" = all available = 0xFF */
#define GROUP_NSS_ALL           0xFF

/* cld80211 multicast group numbers (from constants.md) */
#define CLD80211_GROUP_PER_PKT_STATS  29
#define CLD80211_GROUP_DIAG_EVENTS    30
#define CLD80211_GROUP_OEM_MSGS       32

/* Netlink poll timeout: ~10 seconds */
#define POLL_TIMEOUT_SEC 10

/* --- Forward declarations --- */
static int nl_err_to_errno(int err);
static void hexdump(const char *label, const unsigned char *data, size_t len);
static unsigned char *build_cfr_vendor_data(size_t *out_len);
static int resolve_family(struct nl_sock *sock, const char *name, uint32_t *family_id);
static struct nl_msg *build_vendor_msg(struct nl_sock *sock,
                                        uint32_t nl80211_family,
                                        int ifindex,
                                        const unsigned char *vendor_data,
                                        size_t vendor_data_len);
static int send_and_wait_ack(struct nl_sock *sock, struct nl_msg *msg, int *ack_result);
static void ack_cb(struct nl_msg *msg, void *arg);
static void cld_msg_cb(struct nl_msg *msg, void *arg);

/* --- Helpers --- */

static int nl_err_to_errno(int err)
{
    if (err >= 0)
        return 0;
    if (err == -1)
        return errno;
    if (err == -95)
        return EOPNOTSUPP;
    return -err;
}

static void hexdump(const char *label, const unsigned char *data, size_t len)
{
    if (len == 0)
        return;
    printf("[%s] %zu bytes:\n", label, len);
    for (size_t i = 0; i < len; i += 16) {
        printf("  %04zx: ", i);
        for (size_t j = 0; j < 16 && i + j < len; j++)
            printf("%02x ", data[i + j]);
        for (size_t j = len - i; j < 16; j++)
            printf("   ");
        printf(" ");
        for (size_t j = 0; j < 16 && i + j < len; j++) {
            unsigned char c = data[i + j];
            putchar(c >= 0x20 && c <= 0x7e ? c : '.');
        }
        putchar('\n');
    }
}

/* Build a nested vendor data blob for PEER_CFR_CAPTURE_CFG:
   PASSIVE group capture (RX-triggered, no solicitation → no TX):
     PERIODIC_CFR_CAPTURE_ENABLE(6) = 1
     PEER_CFR_CAPTURE_TYPE(11)      = TA_RA (3)
     GROUP_TABLE(14) > GROUP_ENTRY(15):
       GROUP_NUMBER(16)=0,
       GROUP_RA(18)=00:00:00:00:00:00, GROUP_RA_MASK(20)=00:00:00:00:00:00 (match-any)
       GROUP_BW(22)=full, GROUP_NSS(21)=all
   HARD RULE: never set CFR_PEER_MAC_ADDR(1) + PEER_CFR_ENABLE(2) + PEER_CFR_METHOD(5)
   (the solicited path transmits and is forbidden).
*/
static unsigned char *build_cfr_vendor_data(size_t *out_len)
{
    struct nlattr *nested;
    unsigned char buf[1024];
    int ret;

    memset(buf, 0, sizeof(buf));

    nested = (struct nlattr *)buf;
    nla_init(nested, sizeof(buf), NLA_NESTED);
    ret = nla_put_u8(nested, CFR_ATTR_PERIODIC_CFR_CAPTURE_ENABLE, 1);
    if (ret < 0) {
        fprintf(stderr, "build_cfr_vendor_data: nla_put_u8 PERIODIC_CFR_CAPTURE_ENABLE failed: %s\n",
                nl_geterror(ret));
        return NULL;
    }

    ret = nla_put_u8(nested, CFR_ATTR_PEER_CFR_CAPTURE_TYPE, CFR_CAPTURE_TA_RA);
    if (ret < 0) {
        fprintf(stderr, "build_cfr_vendor_data: nla_put_u8 PEER_CFR_CAPTURE_TYPE failed: %s\n",
                nl_geterror(ret));
        return NULL;
    }

    /* GROUP_TABLE(14) > GROUP_ENTRY(15) */
    struct nlattr *gt, *ge;
    gt = nla_nest_start(nested, CFR_ATTR_PEER_CFR_GROUP_TABLE);
    if (!gt) {
        fprintf(stderr, "build_cfr_vendor_data: nla_nest_start GROUP_TABLE failed\n");
        return NULL;
    }

    ge = nla_nest_start(nested, CFR_ATTR_GROUP_ENTRY);
    if (!ge) {
        fprintf(stderr, "build_cfr_vendor_data: nla_nest_start GROUP_ENTRY failed\n");
        nla_nest_end(nested, gt);
        return NULL;
    }

    /* GROUP_NUMBER(16) = 0 */
    ret = nla_put_u8(nested, CFR_ATTR_GROUP_NUMBER, 0);
    if (ret < 0) {
        fprintf(stderr, "build_cfr_vendor_data: nla_put_u8 GROUP_NUMBER failed: %s\n",
                nl_geterror(ret));
        nla_nest_end(nested, ge);
        nla_nest_end(nested, gt);
        return NULL;
    }

    /* GROUP_RA(18) = 00:00:00:00:00:00 (match-any via RA_MASK) */
    unsigned char ra[6] = {0,0,0,0,0,0};
    ret = nla_put(nested, CFR_ATTR_GROUP_RA, 6, ra);
    if (ret < 0) {
        fprintf(stderr, "build_cfr_vendor_data: nla_put GROUP_RA failed: %s\n",
                nl_geterror(ret));
        nla_nest_end(nested, ge);
        nla_nest_end(nested, gt);
        return NULL;
    }

    /* GROUP_RA_MASK(20) = 00:00:00:00:00:00 (match-any) */
    ret = nla_put(nested, CFR_ATTR_GROUP_RA_MASK, 6, ra);
    if (ret < 0) {
        fprintf(stderr, "build_cfr_vendor_data: nla_put GROUP_RA_MASK failed: %s\n",
                nl_geterror(ret));
        nla_nest_end(nested, ge);
        nla_nest_end(nested, gt);
        return NULL;
    }

    /* GROUP_BW(22) = full (80 MHz = 8) */
    ret = nla_put_u8(nested, CFR_ATTR_GROUP_BW, GROUP_BW_FULL);
    if (ret < 0) {
        fprintf(stderr, "build_cfr_vendor_data: nla_put_u8 GROUP_BW failed: %s\n",
                nl_geterror(ret));
        nla_nest_end(nested, ge);
        nla_nest_end(nested, gt);
        return NULL;
    }

    /* GROUP_NSS(21) = all (0xFF) */
    ret = nla_put_u8(nested, CFR_ATTR_GROUP_NSS, GROUP_NSS_ALL);
    if (ret < 0) {
        fprintf(stderr, "build_cfr_vendor_data: nla_put_u8 GROUP_NSS failed: %s\n",
                nl_geterror(ret));
        nla_nest_end(nested, ge);
        nla_nest_end(nested, gt);
        return NULL;
    }

    nla_nest_end(nested, ge);
    nla_nest_end(nested, gt);

    size_t len = nla_len(nested);
    unsigned char *out = malloc(len);
    if (!out) {
        fprintf(stderr, "build_cfr_vendor_data: malloc(%zu) failed\n", len);
        return NULL;
    }
    memcpy(out, buf, len);
    *out_len = len;
    return out;
}

static int resolve_family(struct nl_sock *sock, const char *name, uint32_t *family_id)
{
    *family_id = genl_ctrl_resolve(sock, name);
    if (*family_id == 0) {
        fprintf(stderr, "resolve_family: genl_ctrl_resolve('%s') failed: %s\n",
                name, strerror(errno));
        return -1;
    }
    return 0;
}

static struct nl_msg *build_vendor_msg(struct nl_sock *sock,
                                        uint32_t nl80211_family,
                                        int ifindex,
                                        const unsigned char *vendor_data,
                                        size_t vendor_data_len)
{
    struct nl_msg *msg;
    int ret;

    msg = nlmsg_alloc();
    if (!msg) {
        fprintf(stderr, "build_vendor_msg: nlmsg_alloc failed: %s\n", strerror(errno));
        return NULL;
    }

    genlmsg_put(msg, nl_socket_get_fd(sock), NL_AUTO_PORT, nl80211_family,
                0, 0, NL80211_CMD_VENDOR, 0);
    if (!msg) {
        fprintf(stderr, "build_vendor_msg: genlmsg_put failed\n");
        nlmsg_free(msg);
        return NULL;
    }

    ret = nla_put_u32(msg, NL80211_ATTR_IFINDEX, ifindex);
    if (ret < 0) {
        fprintf(stderr, "build_vendor_msg: nla_put_u32 NL80211_ATTR_IFINDEX failed: %s\n",
                nl_geterror(ret));
        nlmsg_free(msg);
        return NULL;
    }

    ret = nla_put_u32(msg, NL80211_ATTR_VENDOR_ID, QCA_VENDOR_ID);
    if (ret < 0) {
        fprintf(stderr, "build_vendor_msg: nla_put_u32 NL80211_ATTR_VENDOR_ID failed: %s\n",
                nl_geterror(ret));
        nlmsg_free(msg);
        return NULL;
    }

    ret = nla_put_u32(msg, NL80211_ATTR_VENDOR_SUBCMD, PEER_CFR_CAPTURE_CFG);
    if (ret < 0) {
        fprintf(stderr, "build_vendor_msg: nla_put_u32 NL80211_ATTR_VENDOR_SUBCMD failed: %s\n",
                nl_geterror(ret));
        nlmsg_free(msg);
        return NULL;
    }

    ret = nla_put_data(msg, vendor_data, (int)vendor_data_len);
    if (ret < 0) {
        fprintf(stderr, "build_vendor_msg: nla_put_data NL80211_ATTR_VENDOR_DATA failed: %s\n",
                nl_geterror(ret));
        nlmsg_free(msg);
        return NULL;
    }

    return msg;
}

static int send_and_wait_ack(struct nl_sock *sock, struct nl_msg *msg, int *ack_result)
{
    int err;
    struct nl_cb *cb;

    cb = nl_cb_alloc(NL_CB_DEFAULT);
    if (!cb) {
        fprintf(stderr, "send_and_wait_ack: nl_cb_alloc failed: %s\n", strerror(errno));
        return -1;
    }

    nl_cb_set(cb, NL_CB_ACK, NL_CB_CUSTOM, ack_cb, ack_result);

    err = nl_send_msg(sock, msg);
    if (err < 0) {
        fprintf(stderr, "send_and_wait_ack: nl_send_msg failed: %s\n", strerror(errno));
        nl_cb_free(cb);
        return err;
    }

    err = nl_recvmsgs(sock, cb);
    if (err < 0) {
        fprintf(stderr, "send_and_wait_ack: nl_recvmsgs failed: %s\n", strerror(errno));
    }

    nl_cb_free(cb);
    return err;
}

static void ack_cb(struct nl_msg *msg, void *arg)
{
    int *result = (int *)arg;
    int err = nlmsg_routing_error(msg);
    *result = nl_err_to_errno(err);

    struct nlmsghdr *nlh = nlmsg_hdr(msg);
    if (nlh && NLMSG_OK(nlh, nlh->nlmsg_len)) {
        fprintf(stdout, "ACK msg: type=%u, flags=0x%04x, seq=%u, pid=%u, len=%u\n",
                nlh->nlmsg_type, nlh->nlmsg_flags, nlh->nlmsg_seq, nlh->nlmsg_pid,
                nlh->nlmsg_len);
        struct nlattr *na;
        for (na = nlmsg_attr_msg(nlh); na != NULL; na = nla_next(na)) {
            fprintf(stdout, "  ACK attr: type=%u, len=%u\n", nla_type(na), nla_len(na));
            if (nla_type(na) == NL80211_ATTR_VENDOR_ERRNO) {
                unsigned int err_val = 0;
                if (nla_get_u32(na, &err_val) == 0) {
                    fprintf(stdout, "    NL80211_ATTR_VENDOR_ERRNO = %u (errno %d: %s)\n",
                            err_val, err_val, strerror(err_val));
                }
            }
        }
    }
}

/* cld80211 multicast message callback: hexdump any payload, labeling the group id */
static void cld_msg_cb(struct nl_msg *msg, void *arg)
{
    struct nlmsghdr *nlh = nlmsg_hdr(msg);
    if (!nlh || !NLMSG_OK(nlh, nlh->nlmsg_len))
        return;

    struct genlmsghdr *gmsg = genlmsg_hdr(nlh);
    if (!gmsg)
        return;

    /* Determine the group id from the genl family + multicast group.
       For cld80211 (family 37), the multicast group number is encoded in
       the genl message header's sequence field / the socket membership.
       We extract the group from the genl header's NL_AUTO_SEQ base.
       Since we subscribed to multiple groups, we identify which one
       delivered this message by checking the message's actual group. */
    uint32_t group_id = 0;
    const char *group_name = "unknown";

    /* The multicast group is available via the genl socket's membership;
       we can infer it from the nlmsghdr's nlmsg_type and the family.
       Since we joined groups 29, 30, 32 on cld80211, we label based on
       which group we expect. For simplicity, we dump with generic label
       and the raw payload. */
    const unsigned char *data = (const unsigned char *)nlmsg_data(nlh);
    size_t len = nlmsg_datalen(nlh);

    if (len > 0) {
        /* Identify group by checking the genl family/multicast context.
           The group number is embedded in the netlink packet's destination
           group; we can extract it via the socket's membership info.
           For now, label as cld80211 multicast with the payload. */
        group_name = "cld80211";

        /* Check if this is a known group by comparing against our subscriptions */
        /* The actual group delivered is reflected in the nlmsg_seq base;
           we can try to match the seq to known groups, but simpler:
           just dump with the family name + raw data. */
        hexdump(group_name, data, len);
    }
}

/* --- Main --- */

int main(void)
{
    struct nl_sock *sock;
    struct nl_sock *cld_sock;
    uint32_t nl80211_family, cld80211_family;
    int ifindex;
    struct nl_msg *msg;
    unsigned char *vendor_data = NULL;
    size_t vendor_data_len = 0;
    int ret, ack_result = -1;
    time_t deadline;
    struct nl_cb *cb;

    fprintf(stdout, "=== QCA CFR passive capture probe (RX-only, no TX) ===\n\n");

    /* --- Step 1: resolve nl80211 and build vendor message --- */
    sock = nl_socket_alloc();
    if (!sock) {
        fprintf(stderr, "main: nl_socket_alloc failed: %s\n", strerror(errno));
        return 1;
    }

    if (nl_connect(sock, NETLINK_GENERIC) < 0) {
        fprintf(stderr, "main: nl_connect(NETLINK_GENERIC) failed: %s\n",
                strerror(errno));
        nl_socket_free(sock);
        return 1;
    }

    if (resolve_family(sock, "nl80211", &nl80211_family) < 0) {
        fprintf(stderr, "main: could not resolve nl80211 family\n");
        nl_socket_free(sock);
        return 1;
    }
    fprintf(stdout, "Resolved nl80211 family id = %u\n", nl80211_family);

    ifindex = if_nametoindex("wlan0");
    if (ifindex == 0) {
        fprintf(stderr, "main: if_nametoindex(\"wlan0\") failed: %s\n", strerror(errno));
        nl_socket_free(sock);
        return 1;
    }
    fprintf(stdout, "Resolved wlan0 ifindex = %d\n", ifindex);

    vendor_data = build_cfr_vendor_data(&vendor_data_len);
    if (!vendor_data) {
        fprintf(stderr, "main: build_cfr_vendor_data failed\n");
        nl_socket_free(sock);
        return 1;
    }
    fprintf(stdout, "Built CFR vendor data: %zu bytes\n", vendor_data_len);

    msg = build_vendor_msg(sock, nl80211_family, ifindex, vendor_data, vendor_data_len);
    if (!msg) {
        fprintf(stderr, "main: build_vendor_msg failed\n");
        free(vendor_data);
        nl_socket_free(sock);
        return 1;
    }
    free(vendor_data);

    /* --- Step 3 (send): send the vendor message and print ACK result --- */
    fprintf(stdout, "\n--- Sending NL80211_CMD_VENDOR PEER_CFR_CAPTURE_CFG (passive group capture) ---\n");
    ret = send_and_wait_ack(sock, msg, &ack_result);
    nlmsg_free(msg);

    if (ret < 0) {
        fprintf(stderr, "main: send failed with libnl err %d (errno %d: %s)\n",
                ret, -ret, strerror(-ret));
    } else {
        fprintf(stdout, "Send+recv completed, libnl err = %d\n", ret);
    }

    fprintf(stdout, "ACK result / errno = %d", ack_result);
    if (ack_result == 0)
        fprintf(stdout, " (success)");
    else if (ack_result == -EPERM)
        fprintf(stdout, " (-EPERM: feature disabled / not permitted)");
    else if (ack_result == -EOPNOTSUPP)
        fprintf(stdout, " (-EOPNOTSUPP: subcmd not supported)");
    else if (ack_result == -EINVAL)
        fprintf(stdout, " (-EINVAL: invalid argument)");
    else if (ack_result < 0)
        fprintf(stdout, " (%s)", strerror(-ack_result));
    fprintf(stdout, "\n");

    nl_socket_free(sock);

    /* --- Step 4: resolve cld80211, join multicast groups, poll for events --- */
    fprintf(stdout, "\n--- Resolving cld80211 family and joining multicast groups ---\n");

    cld_sock = nl_socket_alloc();
    if (!cld_sock) {
        fprintf(stderr, "main: nl_socket_alloc (cld) failed: %s\n", strerror(errno));
        return 1;
    }

    if (nl_connect(cld_sock, NETLINK_GENERIC) < 0) {
        fprintf(stderr, "main: nl_connect(NETLINK_GENERIC) (cld) failed: %s\n",
                strerror(errno));
        nl_socket_free(cld_sock);
        return 1;
    }

    if (resolve_family(cld_sock, "cld80211", &cld80211_family) < 0) {
        fprintf(stderr, "main: could not resolve cld80211 family\n");
        nl_socket_free(cld_sock);
        return 1;
    }
    fprintf(stdout, "Resolved cld80211 family id = %u\n", cld80211_family);

    /* Join per_pkt_stats (29), diag_events (30), oem_msgs (32) */
    if (nl_socket_add_membership(cld_sock, cld80211_family,
                                  CLD80211_GROUP_PER_PKT_STATS) < 0) {
        fprintf(stderr, "main: nl_socket_add_membership(per_pkt_stats) failed: %s\n",
                strerror(errno));
    } else {
        fprintf(stdout, "Joined cld80211 group %d (per_pkt_stats)\n",
                CLD80211_GROUP_PER_PKT_STATS);
    }

    if (nl_socket_add_membership(cld_sock, cld80211_family,
                                  CLD80211_GROUP_DIAG_EVENTS) < 0) {
        fprintf(stderr, "main: nl_socket_add_membership(diag_events) failed: %s\n",
                strerror(errno));
    } else {
        fprintf(stdout, "Joined cld80211 group %d (diag_events)\n",
                CLD80211_GROUP_DIAG_EVENTS);
    }

    if (nl_socket_add_membership(cld_sock, cld80211_family,
                                  CLD80211_GROUP_OEM_MSGS) < 0) {
        fprintf(stderr, "main: nl_socket_add_membership(oem_msgs) failed: %s\n",
                strerror(errno));
    } else {
        fprintf(stdout, "Joined cld80211 group %d (oem_msgs)\n",
                CLD80211_GROUP_OEM_MSGS);
    }

    /* Set up a receive callback that hexdumps any payload labeled by group id */
    cb = nl_cb_alloc(NL_CB_DEFAULT);
    if (!cb) {
        fprintf(stderr, "main: nl_cb_alloc (cld) failed: %s\n", strerror(errno));
        nl_socket_free(cld_sock);
        return 1;
    }

    nl_cb_set(cb, NL_CB_MSG_IN, NL_CB_CUSTOM, cld_msg_cb, NULL);

    fprintf(stdout, "\n--- Polling cld80211 for ~%d seconds ---\n", POLL_TIMEOUT_SEC);
    deadline = time(NULL) + POLL_TIMEOUT_SEC;

    while (time(NULL) < deadline) {
        fd_set fds;
        struct timeval tv;

        FD_ZERO(&fds);
        FD_SET(nl_socket_get_fd(cld_sock), &fds);
        tv.tv_sec = 1;
        tv.tv_usec = 0;

        int sel = select(nl_socket_get_fd(cld_sock) + 1, &fds, NULL, NULL, &tv);
        if (sel < 0) {
            if (errno == EINTR)
                continue;
            fprintf(stderr, "main: select failed: %s\n", strerror(errno));
            break;
        }
        if (sel == 0)
            continue;

        ret = nl_recvmsgs(cld_sock, cb);
        if (ret < 0) {
            if (ret == -NLE_AGAIN || ret == -NLE_ENODATA)
                continue;
            fprintf(stderr, "main: nl_recvmsgs (cld) failed: %s\n", strerror(errno));
            break;
        }
    }

    nl_cb_free(cb);
    nl_socket_free(cld_sock);

    fprintf(stdout, "\n=== Probe finished ===\n");
    return 0;
}
