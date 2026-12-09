# M1 Wi‑Fi sensing — discovered constants & Stage‑0 egress verdict

Device: nubia NX819J (RedMagic 12 Pro), SM8975, Android 17, kernel 6.18.21.
Driver: `qca_cld3_fig_v2` (qcacld‑3.0, FullMAC). Netlink helper: `cnss_nl`.
Discovery date: 2026‑12‑09, in the Kali chroot (`/data/local/nhsystem/kali-arm64`).
All values below were verified **empirically on this device** unless marked otherwise.

## Interface / radio (live, at discovery time)
- Wi‑Fi interface: `wlan0`, **ifindex 56**, wiphy 1, type managed (STA).
- Associated on **channel 149 / 5745 MHz, 80 MHz, HE (11ax), NSS 2** (center1 5775 MHz).
- `kptr_restrict = 0` (kernel log symbols/strings readable).

## Generic‑netlink families & groups (verified via libnl `genl_ctrl_resolve`)
> `genl ctrl list`/`get name cld80211` from the Kali `genl` CLI **crashes**
> (stack‑smashing) on this kernel — use libnl programmatic resolve, not the CLI.

- **nl80211**: family id **35**. Multicast groups:
  `config`=19, `scan`=20, `regulatory`=21, `mlme`=22, **`vendor`=23**, `nan`=24, `testmode`=25.
- **cld80211**: family id **37**. Multicast groups:
  `svc_msgs`=26, `host_logs`=27, `fw_logs`=28, `per_pkt_stats`=29,
  `diag_events`=30, `fatal_events`=31, `oem_msgs`=32, `opt_dp_logs`=33.
- Egress channel for sensing data = **cld80211** (per CLAUDE.md; debugfs exposes no spectral/CFR nodes). Membership join (`nl_socket_add_membership`) on groups 28–32 succeeds from userspace.

## QCA vendor control path
- Vendor OUI = **0x001374**.
- Transport = nl80211 `NL80211_CMD_VENDOR` with `NL80211_ATTR_VENDOR_ID` / `_SUBCMD` / `_DATA`.
- **Verified working**: a registered spectral subcmd returns a real vendor reply; an
  unregistered subcmd (9999) returns **‑95 (EOPNOTSUPP)** — clean discrimination, so the
  QCA vendor dispatch is live and reachable from userspace.

### Vendor subcommand ids (`enum qca_nl80211_vendor_subcmds`, header‑confirmed + on‑device)
| subcmd | id | on‑device result |
|---|---|---|
| `SPECTRAL_SCAN_START` | 154 | **‑1 (EPERM)** — see verdict |
| `SPECTRAL_SCAN_STOP` | 155 | ‑1 (EPERM) |
| `SPECTRAL_SCAN_GET_CONFIG` | 158 | (not exercised) |
| `SPECTRAL_SCAN_GET_CAP_INFO` | 160 | ‑22 (EINVAL) — registered, wants an attr |
| `SPECTRAL_SCAN_GET_STATUS` | 161 | **reply OK** (IS_ENABLED u32) |
| `PEER_CFR_CAPTURE_CFG` | 173 | not exercised (would TX — see verdict) |

### `enum qca_wlan_vendor_attr_spectral_scan` (config attrs; source qca-vendor.h)
```
INVALID=0 SCAN_COUNT=1 SCAN_PERIOD=2 PRIORITY=3 FFT_SIZE=4 GC_ENA=5 RESTART_ENA=6
NOISE_FLOOR_REF=7 INIT_DELAY=8 NB_TONE_THR=9 STR_BIN_THR=10 WB_RPT_MODE=11
RSSI_RPT_MODE=12 RSSI_THR=13 PWR_FORMAT=14 RPT_MODE=15 BIN_SCALE=16 DBM_ADJ=17
CHN_MASK=18 COOKIE=19 FFT_PERIOD=20 SHORT_REPORT=21 DEBUG_LEVEL=22 REQUEST_TYPE=23
FREQUENCY=24 SCAN_MODE=25 ERROR_CODE=26 DMA_RING_DEBUG=27 DMA_BUFFER_DEBUG=28
FREQUENCY_2=29   (MAX=29; no DATA_TRANSPORT_MODE in this header rev → egress defaults to netlink)
```
- `qca_wlan_vendor_spectral_scan_mode`: NORMAL=0, AGILE=1.
- `qca_wlan_vendor_attr_spectral_scan_request_type`: SCAN_AND_CONFIG=0, SCAN=1, CONFIG=2.
- `qca_wlan_vendor_attr_spectral_scan_status`: IS_ENABLED=1, IS_ACTIVE=2, MODE=3.
- `qca_wlan_vendor_attr_spectral_cap`: INVALID=0, PHYDIAG=1, RADAR=2, SPECTRAL=3,
  ADVANCED_SPECTRAL=4, HW_GEN=5, FORMULA_ID=6, LOW/HIGH_LEVEL_OFFSET=7/8, RSSI_THR=9,
  DEFAULT_AGC_MAX_GAIN=10, AGILE_SPECTRAL=11, AGILE_SPECTRAL_160=12, AGILE_SPECTRAL_80_80=13,
  NUM_DETECTORS_{20,40,80,160,80P80}_MHZ=14..18.

### `enum qca_wlan_vendor_peer_cfr_capture_attr` (CFR config attrs; source qca-vendor.h)
```
INVALID=0 CFR_PEER_MAC_ADDR=1 PEER_CFR_ENABLE=2 PEER_CFR_BANDWIDTH=3
PEER_CFR_PERIODICITY=4 PEER_CFR_METHOD=5 PERIODIC_CFR_CAPTURE_ENABLE=6
PEER_CFR_VERSION=7 PEER_CFR_ENABLE_GROUP_BITMAP=8 PEER_CFR_DURATION=9
PEER_CFR_INTERVAL=10 PEER_CFR_CAPTURE_TYPE=11 PEER_CFR_UL_MU_MASK=12
PEER_CFR_FREEZE_TLV_DELAY_COUNT=13 PEER_CFR_GROUP_TABLE=14 GROUP_ENTRY=15
GROUP_NUMBER=16 GROUP_TA=17 GROUP_RA=18 GROUP_TA_MASK=19 GROUP_RA_MASK=20
GROUP_NSS=21 GROUP_BW=22 GROUP_MGMT_FILTER=23 GROUP_CTRL_FILTER=24 GROUP_DATA_FILTER=25
```
- `qca_wlan_vendor_cfr_method`: QOS_NULL=0, QOS_NULL_WITH_PHASE=1, PROBE_RESPONSE=2.
- `qca_wlan_vendor_cfr_capture_type`: DIRECT_FTM=0, ALL_FTM_ACK=1, DIRECT_NDPA_NDP=2,
  TA_RA=3, ALL_PACKET=4, NDPA_NDP_ALL=5.

## STAGE‑0 GATE VERDICT: **SPECTRAL PATH BLOCKED (firmware feature‑gated)**

**What works (userspace confirmed):** the QCA nl80211 vendor control transport is live and
reachable (GET_STATUS returns data; bogus subcmd → EOPNOTSUPP), and the cld80211 egress
family + multicast groups exist and are joinable from userspace. The *mechanism* is sound.

**Why spectral is blocked:** `SPECTRAL_SCAN_START` returns **EPERM** and the kernel log states
verbatim:

> `fig_v2: [SPECTRAL] ucfg_spectral_control: Spectral feature is disabled`

This is the UMAC component flag `spectral_feature_disable` (set from cfg at PSOC init), not a
bad‑argument rejection. It is **not userspace‑enableable on this device**:
- no `/sys/module/qca_cld3_fig_v2/parameters/*` spectral/cfr toggle (12 params, none relevant);
- the WCNSS ini lives on **read‑only `/vendor`** and the flag is read once at driver load;
- locked bootloader + temp‑root + RAM‑only ⇒ **no partition write, no driver reload** to change it.

No spectral FFT event could be captured → `fixtures/spectral_fft.bin` was not produced.

**CFR/CSI path: not exercised.** CFR is the data the motion detector actually consumes and may
be gated differently, but every CFR *solicited* mode (QOS_NULL / PROBE_RESPONSE / NDPA_NDP)
causes the radio to **transmit**, which violates the project's hard "no TX to configure sensing"
constraint. Whether a passive `TA_RA`/`ALL_PACKET` capture type is RX‑only on this firmware is
unconfirmed. **This is a user decision**, not one to take unilaterally.

### Consequence for the plan
Per the plan's Task 0 Step 5, a blocked gate means **stop and re‑plan for the hybrid/LKM egress**
(the `rm12_wifi_sense` LKM fallback named in CLAUDE.md). Tasks 2–7 (spectral/CFR config builders,
cld80211 receiver, CLIs) must **not** be built against the pure‑userspace spectral path, because
it does not egress. Options for the re‑plan:
1. **LKM fallback** — a companion `.ko` that resolves the driver's spectral/CFR symbols and either
   flips `spectral_feature_disable` / calls the start path directly, or taps the sample buffer,
   egressing over cld80211 (the transport is already proven).
2. **CFR‑first userspace** — if the user authorizes minimal TX to their own AP (or confirms a
   passive `TA_RA` mode is RX‑only here), retarget Task 0's fixture to a CFR event and proceed
   with CSI‑based motion sensing (the project's primary goal), leaving spectral to the LKM.
3. Re‑scope M1 to the capture/motion **core + formats** (host‑tested, device‑independent) now, and
   gate the live radio path on (1) or (2).

## LKM re‑plan — spectral/CFR feature‑gate RE (verified 2026‑12‑09)

User chose: build the `rm12_wifi_sense` LKM to clear the gate, **and** a passive CFR probe.

Driver `.ko`: `/vendor_dlkm/lib/modules/qca_cld3_fig_v2.ko` (22 MB, ELF aarch64 relocatable,
**not stripped**, BuildID sha1 `2bd30ad043f55a3f491a1abfedb4aef1e9a60d37`). Live module base this
boot = `0xffffffdd4ac06000`; **runtime addr = base + .ko .text offset** — verified: `_ini` .ko
`0x569cbc` + base = kallsyms `0xffffffdd4b16fcbc`. (Base is per‑boot; resolve live via kallsyms.)

### Spectral disable flag
- `ucfg_spectral_control(pdev, req)` @`0x56975c`: calls
  `wlan_spectral_is_feature_disabled_pdev(pdev)`; if set → logs *"Spectral feature is disabled"*
  and returns `0x27` (→ EPERM). Enabled dispatch: `psoc = *(pdev + 0x50)`; `priv =
  wlan_objmgr_psoc_get_comp_private_obj(psoc, 0x13)`; `op = *(priv + 0x30)`; `blr op`.
- `wlan_spectral_is_feature_disabled_{ini,psoc}` @`0x569cbc`/`0x569d0c`: identical body —
  `return bit7 of *(u8 *)(psoc + 0x1E)`. `create_handler` passes the **objmgr psoc** (arg0) to
  `_psoc`, so the cached ini disable bit is **`psoc + 0x1E`, bit 7** (1 = disabled).
- `create_handler` @`0x5682f8`: `wlan_spectral_init_psoc_feature_cap(psoc)` then
  `qdf_mem_malloc(0xF0)` comp‑priv, `priv[0]=psoc`, attached at comp id `0x13`
  (`WLAN_UMAC_COMP_SPECTRAL`).
- objmgr getter @`0x60070`: `wlan_objmgr_psoc_get_comp_private_obj(psoc, id) = *(void **)(psoc +
  2144 + id*8)`.
- `wlan_spectral_is_feature_disabled_pdev(pdev)` @`0x569d5c` — the ACTUAL gate `ucfg` calls — is
  DIFFERENT from `_psoc`/`_ini`: `disabled = ((u32 at pdev+0x10) & 0x1F0) == 0x1F0`, a per-mode
  disable bitmap latched at pdev-spectral init. So `psoc+0x1E` is only the ini *source*; the
  runtime gate is **`pdev+0x10` bits `0x1F0`**. (Clearing `psoc+0x1E` alone does NOT open it.)
- **ENABLE spectral (VERIFIED on-device 2026-12-09):** clear `pdev+0x10` bits `0x1F0`
  (`*(u32*)(pdev+0x10) &= ~0x1F0`) and the ini source (`*(u8*)(psoc+0x1E) &= ~0x80`). LKM
  `kernel/rm12_wifi_sense.c` does both on the live psoc/pdev — `wlan_objmgr_get_psoc_by_id(0,4)`
  → `wlan_objmgr_get_pdev_by_id(psoc,0,4)`, oracle `_pdev`. Observed: word[0x10] 0x1F0→0x0,
  byte[0x1E] 0x80→0x00, disabled 1→0. Reversible on unload. Pending: confirm SPECTRAL_SCAN_START
  no longer returns EPERM from userspace (gate-level proof done via the driver's own oracle).

### CFR disable flag
- `wlan_cfr_is_feature_disabled(x0)` @`0x561ff8`: `return (bit0 of *(u8 *)(x0 + 0x10)) == 0`
  (i.e. bit0 **clear** = disabled — inverted vs spectral).
- **ENABLE cfr:** `*(u8 *)(x0 + 0x10) |= 0x01`.  CFR create handlers: psoc `0x55ced4`, pdev
  `0x55cfac`, peer `0x55d3a0`. *(TODO: disasm the CFR gate caller to pin whether x0 is
  psoc / pdev / cfr‑comp‑priv.)*

### LKM approach (decided)
Resolve a live `psoc` (method per `kernel/rm12_mon_inject.c`), **read‑verify** the byte, clear/set
the bit, restore original on unload — reversible, data‑only, no `.text` patch. Fallback if psoc
acquisition proves fragile: patch each leaf to `mov w0,#0; ret` via `aarch64_insn_patch_text`
(leaves are called by direct `bl` → not KCFI‑checked, so patching the callee body is CFI‑safe).
