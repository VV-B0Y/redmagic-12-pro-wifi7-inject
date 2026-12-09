# M1 — Onboard Wi‑Fi Sensing (Spectral + CSI/CFR) — Design

> **Date:** 2026-12-09 · **Status:** draft for sign-off · **Milestone:** Phase 1 / M1 of [../../ROADMAP.md](../../ROADMAP.md) · **Approach:** userspace-first (chosen in brainstorming)

## 1. Intent & why
Turn the RedMagic 12 Pro's **internal Wi‑Fi 7 radio** into an onboard RF sensing instrument: a live **spectral (FFT)** view of the channel and per‑subcarrier **CSI/CFR** capture — on a locked‑bootloader, stock‑kernel device, **userspace‑first** (no persistent kernel module unless forced). Why: push the device's onboard capability, learn the QCA sensing stack hands‑on, and land a genuine "first" (internal Wi‑Fi 7 CSI/spectral off a FullMAC phone) worth other devs' attention. A fast, visible win (spectrum) comes before the novel one (CSI).

## 2. Goals / Non‑goals / Anti‑goals
**Goals**
- **Stage 1 — spectral:** configure + start a spectral scan on the internal radio and render a **live spectrum** (FFT magnitude vs subcarrier/frequency), with a clean restore path.
- **Stage 2 — CSI:** configure **CFR‑RCC** capture and stream **per‑subcarrier complex CSI** to a capture file + a simple visualizer.
- **Stage 3 — motion detection:** from the live CSI stream, compute a **motion/presence score** and a **binary motion indicator**, shown live and logged, after a short static‑baseline calibration.
- **Userspace‑first:** a small tool (`rm12-sense`) drives it; no persistent kernel module if the vendor path is reachable.
- **Coexistence & recovery:** sensing runs without bricking the radio and is always restorable via `rm12-wifi` managed/reset or reboot; ideally coexists with the `rm12_mon_inject` vdev.

**Non‑goals (M1)**
- **ML gesture/activity classification, people‑counting, or localization** (later phase). M1's motion detection is a **threshold/variance presence‑and‑motion** result, not a trained classifier.
- The full **PIP‑RF cockpit** (Horizon H3). M1 ships a minimal standalone visualizer only.
- Peripheral radios / SDR (Horizon H1).

**Anti‑goals (failure even if it "works")**
- Requiring an unlocked bootloader, custom kernel, or driver replacement.
- Any change that could leave the radio or phone unrecoverable without reflash.
- **Transmitting** in order to configure sensing — sensing is passive/receive; CFR uses existing/solicited frames and the driver supports **non‑associated** capture.

## 3. Constraints
- Locked bootloader; temp‑root (KernelSU) + RAM‑only modules. No partition writes.
- FullMAC `qca_cld3_fig_v2`; **no** mac80211 debugfs spectral path.
- **debugfs** is unmounted by default; mountable with root, but exposes **no** spectral/CFR control or relay nodes (verified: `wlan0` debug dir has only `ll_stats, mib_stats, offload_info, pattern_gen, roam_stats, wow_pattern`). debugfs is therefore **not** a control or egress path.
- **No `iw` / `cfg80211tool`** on device. Present: `athdiag`, `cnss_diag`, `wpa_cli` (+ wpa_supplicant service).
- `kptr_restrict=0` → symbols resolvable (enables the LKM fallback, same as the injector).
- **Safety:** authorized/own hardware only; never kill system/UI/**camera** processes; restore via managed/reset/reboot. (Memory: on‑device recon recovery uses `rm12-wifi` managed/cleanup or reboot, never pkill of system/UI procs.)

## 4. What the device actually exposes (spike findings, 2026‑12‑09)
- **Spectral** WMI/vendor chain present in `qca_cld3_fig_v2`: `spectral_scan_msg_handler`, `convert_spectral_err_code_internal_to_nl` (nl80211 vendor path), `tgt_set_spectral_config` → `target_if_set_spectral_config` → `wmi_unified_vdev_spectral_configure_cmd_send` → `send_vdev_spectral_configure_cmd_tlv`.
- **CFR‑RCC** chain present: `wlan_hdd_cfg80211_peer_cfr_capture_cfg` (cfg80211 vendor handler) → `dp_set_cfr_rcc` → `send_cfr_rcc_cmd_tlv` → `wmi_unified_send_cfr_rcc_cmd`; plus `dp_rx_populate_cfr_non_assoc_sta` (**non‑associated CFR supported**) and `ucfg_cfr_rcc_*` debug counters.
- **Egress fabric:** `cnss_nl` (cld80211 generic‑netlink) loaded → the realistic sample egress.
- **Correction:** the `csi_show` symbol is camera/USB‑C, **not** Wi‑Fi. ROADMAP §3/§11 to be updated.

## 5. Approaches considered
1. **Userspace vendor‑command — CHOSEN.** `rm12-sense` sends QCA nl80211 vendor subcmds to configure spectral + CFR and receives FFT/CFR payloads over cld80211 netlink. *Pros:* smallest footprint, no kernel risk, fits the locked‑stock thesis. *Cons:* we implement the vendor‑subcmd sender + cld80211 receiver ourselves (no stock sender tool); exact subcmd/attr IDs and the cld80211 group pinned at build time.
2. **Companion LKM `rm12_wifi_sense`.** Resolve and call `target_if_set_spectral_config` / `dp_set_cfr_rcc` directly and tap report handlers into a sink we own. *Pros:* total control, guaranteed egress, works even if the vendor path is gated. *Cons:* more code, OTA pointer‑safety + KCFI burden. → **Documented fallback.**
3. **Hybrid.** Userspace control + a thin LKM *only* for egress if netlink proves insufficient. → The escalation path inside #1.

**Decision:** #1, staged spectral→CSI, with #3 then #2 as ordered fallbacks if control or egress is blocked.

## 6. Design decisions made (my calls — check these)
- **Tool:** a single **C** userspace binary `rm12-sense` using **libnl‑3 / libnl‑genl‑3**, **built and run inside the Kali NetHunter chroot (arm64)** where operators already work. Chosen over `wpa_cli VENDOR` (depends on the wpa_supplicant build's vendor passthrough) and over the LKM (reserved as fallback).
  - *Cheap early probe (implementation, behind gate):* try `wpa_cli VENDOR 0x1374 …` first; if it can start a spectral scan, it may shortcut Stage‑1 control.
- **Config mechanism:** QCA vendor OUI `0x001374` subcmds — `SPECTRAL_SCAN_*` (stage 1), `PEER_CFR_CAPTURE_CFG` (stage 2).
- **Egress:** bind the cld80211 genl family, join the spectral/CFR multicast group, parse TLV payloads.
- **Capture format:**
  - *Spectral* → compact binary record per FFT report (header: ts, channel, bin count, RSSI/noise floor; then int8/int16 bins) + CSV export.
  - *CSI/CFR* → one record per capture (header: ts, peer, bw, nss, tones; then complex int16 I/Q per subcarrier), laid out to resemble a documented CSI schema (Nexmon‑/Atheros‑CSI‑like) so existing analysis scripts can be reused.
- **Visualizer (M1, minimal):** standalone local renderer (Python/matplotlib, or a one‑file local web page fed by the capture) showing (1) live spectral line/waterfall, (2) CSI amplitude/phase per subcarrier. **Not** the cockpit.
- **Lifecycle/restore:** `rm12-sense start|stop|status`; `stop` fully disables spectral/CFR and returns the radio to normal; hard restore = `rm12-wifi reset` / reboot. Integrate as a `sense` subcommand in the rm12 menu once proven; **deploy like `rm12-wifite`** (usr/local/bin, ksu/bin, module payload).
- **Channel:** sensing follows the connected / injector vdev's channel; add explicit channel‑set for idle sensing in stage 1.
- **Motion‑detection method (M1):** amplitude‑based. Take per‑subcarrier CSI amplitude time series, drop DC/null + noisy edge tones, compute a sliding‑window metric (variance / mean‑abs‑deviation, and/or `1 − correlation` between consecutive CSI vectors), aggregate across tones → a **motion score**; an **adaptive threshold** derived from a static baseline gives the binary indicator. Phase left raw in M1 (CFO/SFO/STO noise); optional phase sanitization later.
- **Built to converge (project principle):** `rm12-sense` is a thin CLI over a **reusable core** (config / capture / detect as a library), emitting **machine‑readable events** (line‑delimited JSON on stdout or a local socket) alongside the binary capture files. The minimal visualizer is a *consumer* of that stream, not the only entry point — so the unified app (**Hermes Pocket** / **squatch**, Horizons H3/H5) can drive and embed `rm12-sense` later without a rewrite. No UI‑only lock‑in. The actual merge is a **separate, later project** gated on proven tools — M1 only leaves the seam, it does not integrate.

## 7. What's left to the builder (resolve in implementation, behind the gate)
- Exact QCA vendor subcmd IDs + nested attribute layout for `SPECTRAL_SCAN` and `PEER_CFR_CAPTURE_CFG` on this driver revision (source: qca‑wifi‑host‑cmn / qcacld‑3.0 headers matching the resolved symbols; cross‑check `cnss_diag` / `athdiag`).
- cld80211 family name + multicast group id carrying FFT/CFR, and the event TLV structure (study cld80211 headers; may require subscribe‑and‑dump).
- CFR specifics on this firmware: RCC parameters, whether non‑assoc capture needs any TX solicitation, and tones/bandwidth at Wi‑Fi 7 (EHT) vs fallback to HE/VHT.
- **CSI sample‑rate adequacy for motion (main risk to the motion goal):** a stable motion score needs a steady CFR capture cadence, which depends on frame traffic to/from the target. Quantify achievable captures/sec (ambient vs lightly solicited) and size the sliding window to match; if cadence is too low, document the floor and the solicitation option.
- Subcarrier selection, sliding‑window length, and baseline/threshold calibration values (tune empirically against a static room, a person walking, and a person still‑but‑present).
- **Stage‑0 verification first:** prove we can start a spectral scan **and** receive one FFT report in userspace before building the rest. If blocked → escalate to hybrid/LKM egress.

## 8. Staged plan sketch (input to writing-plans)
- **Stage 0 — egress proof:** send one spectral config, receive one FFT event. *Decision gate:* userspace vs hybrid.
- **Stage 1 — spectral:** capture + live spectrum viz + start/stop/restore.
- **Stage 2 — CSI:** CFR/CSI capture + CSI viz; non‑assoc capture.
- **Stage 3 — motion:** motion score + binary indicator + static‑baseline calibration, live and logged.
- **Stage 4 — integrate:** `sense` in the rm12 menu; capture‑format docs; a short write‑up stub for the "first."

## 9. For sign-off
M1's bar now includes a **motion/presence detector** (motion score + binary indicator) on top of spectral + CSI capture and visualization — per your call. Trained classification, people‑counting and localization remain later‑phase. Approve this design to proceed to the implementation plan.
