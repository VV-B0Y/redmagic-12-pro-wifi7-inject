# RedMagic 12 Pro — Pentest Platform Roadmap (RF‑first)

> **Status:** living document · **Created:** 2026-12-09 · **Last reconciled with shipped state:** 2026-12-24. **Scope:** this is a long-range research vision, not a committed release plan — most of it (§5 beyond Wi-Fi, §7 Horizons) is unbuilt and may never be built. **What's actually shipped today:** Wi-Fi monitor + raw injection on the internal radio (`rm12_mon_inject`), plus three prebuilt external USB adapter stacks (`rm12-usbwifi`) — see the [README](../README.md) for what's real. **M1 Wi-Fi sensing/CFR (§6, §9) is deprioritized/shelved**, not current focus — it's parked research code, not active work; don't plan around it. The rest of §6 (M2–M6) and all of §7 are unstarted exploration, kept here as notes-to-self, not promises.

---

## 1. Vision & novelty thesis

> **Full onboard RF offense *and* sensing — Wi‑Fi 7, Bluetooth/BLE, NFC, and cellular — on a locked-bootloader, stock-kernel flagship. No unlocked bootloader, no custom kernel, no external hardware.**

The conventional wisdom is that serious mobile RF work (monitor mode, injection, cellular capture) requires an **unlocked bootloader + a custom NetHunter kernel** (e.g. the Loukious sdm845 reference). This project proves that wrong on a **sealed, stock, Wi‑Fi 7 flagship** using only temp-root + companion LKMs that hook the untouched vendor driver.

`rm12_mon_inject` already broke half that belief (Wi‑Fi 7 monitor + injection on a stock locked device). The flagship goal is to break *all* of it: turn a stock gaming phone into a self-contained RF situational-awareness + offense rig that does things people assume are impossible without flashing.

**Why it gets other devs' attention (the "firsts"):**
- Wi‑Fi 7 (802.11be) **CSI / spectral sensing** off an internal Qualcomm FullMAC radio on a phone — no nexmon, no unlocked BL.
- **Onboard cellular DIAG capture** on a kernel-6.18 / SM8975 device with the char device disabled — undocumented silicon.
- All of the above **fused into one cockpit** with on-device NPU classification, on a **locked bootloader**.

---

## 2. Design principles

1. **Onboard-first.** Everything must run on the phone's own silicon. Peripherals (USB Wi‑Fi, SDR, HID/gadget) are a *later* phase, already solved elsewhere and easy to bolt on.
2. **Reuse before reinvent.** Pull from the existing ecosystem (`android-research`, `Grenigotchi`, `rtwo-rf-ops`, `nh-modern-wifi-shim`, `guide`, `rog8-ai-engine`) rather than rebuilding.
3. **Helper-as-a-platform.** The companion-LKM method (resolve stock symbols → `__nocfi` call into the vendor driver → expose a capability) is a *pattern*, instantiated once per capability (`rm12_mon_inject`, `rm12_wifi_sense`, `rm12_diag`, …).
4. **Stock & locked-BL safe.** No partition flashing, no driver replacement. Temp-root (KernelSU) + RAM-loaded LKMs only; everything clears on reboot.
5. **Non-destructive & recoverable.** Never kill system/UI/camera processes. Every capability has a clean restore path (`managed`/`reset`/reboot). Post-OTA pointer-safety checks before hooking.
6. **One cockpit, and it teaches.** A single UI across all radios, plus an interactive coach so the device explains each capability as you use it.
7. **Authorized use only.** Own hardware / lab. Active RF (injection, deauth, cellular TX) stays scoped to owned equipment.
8. **Build to converge.** Every tool ships standalone *and* with a clean integration seam — a library-able core, machine-readable I/O, and stable formats — so it folds into the existing apps (**Hermes Pocket**, **squatch**) and converges toward **one unified tool that does everything** (see H3/H5). No dead-end one-offs. The actual merge is a **separate, later project**, started only once we have **proven, working tools worth folding in** — we build the *seam* now, not the merge.

---

## 3. Feasibility verdicts (from the 2026-12-09 on-device probe)

| Feature | Verdict | Evidence on this device |
|---|---|---|
| Wi‑Fi monitor + injection | ✅ **proven** | `rm12_mon_inject` live (tx_ok tracked, OTA frames confirmed) |
| **Wi‑Fi sensing (spectral + CSI/CFR)** | ✅✅ **strong green** | stock driver exports the full pipeline: `_target_if_set_spectral_config`, `__spectral_scan_msg_handler`, `extract_spectral_fft_size_caps_tlv`; CSI via `dp_set_cfr_rcc`, `__wlan_hdd_cfg80211_peer_cfr_capture_cfg`, `dp_rx_populate_cfr_non_assoc_sta`, `csi_show` |
| **Onboard cellular DIAG** | 🟡 **reachable, needs a bridge** | `/dev/diag` char gone (kernel 6.18), **but** USB-FFS diag present (`ffs.diag`, `ffs.diag_mdm`, `ffs.diag_mdm2`, `/dev/ffs-diag*`), QRTR/QMI/MHI fabric loaded, modem `remoteproc0 = mss` up |
| Bluetooth / BLE | ✅ **green** | `btqca` + `hci_uart` loaded, `bt_cp_ctrl` node |
| NFC | ✅ **green** | `st21nfc` + `st54spi` (ST NFC), `nfc.initialized=true` |
| NPU / Hexagon ML | ✅ **green** | `fastrpc-cdsp`, `fastrpc-cdsp-secure`, `fastrpc-nsp1000`, cdsp remoteproc up |

---

## 4. Architecture

Layered, modular, reuse-first:

```
┌─────────────────────────────────────────────────────────────┐
│  TEACHING: guide coach (ELI5/Pro lessons, koans, wizards)     │
├─────────────────────────────────────────────────────────────┤
│  COCKPIT: one web console + live multi-radio timeline         │
├─────────────────────────────────────────────────────────────┤
│  AUTONOMY: Grenigotchi (Wi‑Fi now → multi-radio)              │
│  INTELLIGENCE: NPU classifier / smart WIDS (fastrpc-cdsp)     │
├─────────────────────────────────────────────────────────────┤
│  HARNESS: rm12 menu + rm12-wifi engine + device-agnostic shim │
├───────────────┬───────────────┬───────────────┬──────────────┤
│ CAPABILITY MODULES (companion LKMs + userspace drivers)       │
│ rm12_mon_inject│ rm12_wifi_sense│ rm12_diag     │ BT / NFC     │
│ (mon+inject)   │ (spectral/CSI) │ (cellular)    │ (hci / HCE)  │
├───────────────┴───────────────┴───────────────┴──────────────┤
│  STOCK, UNTOUCHED vendor driver (qca_cld3_fig_v2) + modem      │
│  KernelSU temp root · locked bootloader · no flashing          │
└─────────────────────────────────────────────────────────────┘
```

### Module / layer map

| Module / layer | Capability | Status |
|---|---|---|
| `rm12_mon_inject` | Wi‑Fi 7 monitor + injection | ✅ proven |
| `rm12_wifi_sense` | WMI spectral scan + CSI/CFR → spectrum waterfall, motion sensing | 🔬 novel — driver features confirmed present, control path to build |
| `rm12_diag` (or local diag→TCP bridge) | onboard cellular DIAG → GSMTAP pcap, IMSI-catcher detection | 🔬 headline frontier — plumbing confirmed, bridge to build |
| BT via `hci_vhci` + `bluebinder` | internal BLE/HCI recon, BT WIDS | ✅ method proven (`rtwo-rf-ops`) |
| NFC (Android HCE / reader) | tag read/clone/emulate, relay | 🟡 small new work |
| NPU classifier (`rog8-ai-engine`) | on-device RF/frame ML, smart WIDS | ✅ NPU path proven |
| Cockpit (PIP‑RF web console) | one UI across all radios + live timeline | ✅ reuse `rtwo-rf-ops` |
| `guide` coach | teaches each capability as you use it | ✅ reuse/extend |
| Autonomy (Grenigotchi) | autonomous hunting, Wi‑Fi now → multi-radio | ✅ reuse |

---

## 5. Capability catalog (everything on the table, by onboard surface)

### Wi‑Fi (internal `qca_cld3_fig_v2` + helper LKMs)
- Handshake capture + crack pipeline (✅ have it)
- **Managed-mode PMKID** via wpa_supplicant (dodges the FullMAC monitor/ACK walls; yields a hash whenever the AP emits PMKID)
- PMF/802.11w-aware tactics (deauth dies on PMF → beacon-flood / CSA / 4-way-timing alternatives)
- **Spectral scan** → real-time spectrum waterfall (RF literacy, interference hunting)
- **CSI / CFR capture** (incl. non-associated STAs) → motion/presence sensing, Wi‑Fi "radar"
- Wi‑Fi 7 (802.11be) research: 6 GHz, MLO, 320 MHz, multi-RU — thin public tooling

### Bluetooth / BLE (internal `btqca`)
- BLE scanning, GATT service enumeration, advertising spoofing
- BT WIDS (detect spam/MITM)

### NFC (internal ST21/ST54)
- Tag read / clone / emulate, Mifare analysis
- HCE relay experiments

### Cellular (onboard modem via DIAG bridge)
- 2G/3G/4G (5G if supported) signaling → GSMTAP pcap → Wireshark
- **Rogue base-station / IMSI-catcher detection** from the modem's own measurements
- Cell survey / neighbor-cell logging

### Sensors & side-channels
- Accelerometer/gyro keystroke inference
- Acoustic keyboard eavesdropping (mics)
- Magnetometer EMI / hidden-electronics sensing

### Covert / air-gap channels (onboard PoCs, two devices)
- Near-ultrasonic audio (speaker ↔ mic)
- Screen-brightness modulation (display → camera)
- Thermal / power covert channels

### USB-C as a sensor (defensive)
- CC-line / USB-PD VDM analysis → malicious-charger / juice-jack detection

### NPU / Hexagon (`fastrpc-cdsp` / `nsp1000`)
- On-device RF/frame classification, modulation recognition
- Smart WIDS: deauth-flood / evil-twin / anomaly detection in real time

### GNSS
- Location logging; GPS-spoofing *detection* (consistency checks)

---

## 6. Phase 1 milestones — onboard RF (current focus)

### M0 — Consolidation & cockpit foundation *(reuse-heavy, fast)*
- Fold existing pieces into one `rm12` cockpit: harness menu, device-agnostic Wi‑Fi shim (`nh-modern-wifi-shim`), handshake→crack, managed-mode PMKID, the `guide` coach.
- **Done when:** one entry point drives scan → capture → crack → teach with no manual hoops, inside the chroot.

### M1 — Wi‑Fi sensing (`rm12_wifi_sense`) 🧊 **shelved/deprioritized, not current focus**
- Drive spectral scan + CSI/CFR off the internal radio; render a spectrum waterfall and a CSI stream; prove non-assoc CFR.
- **Status:** userspace `SPECTRAL_SCAN_START` returns `EPERM` (feature-gated off in the stock `qca_cld3_fig_v2` build); the `rm12_wifi_sense` gate-clear LKM and CFR-enable path were prototyped (see §9), but a usable capture/egress pipeline was more effort than this project currently has time for. Parked, not in progress — see the README's "Wi-Fi Sensing Research" note. Revisit only if priorities change; don't block other milestones on it.
- **Done when (if revived):** live spectral FFT + CSI samples captured from the internal radio, visualized, with a clean restore path.

### M2 — Cellular DIAG bridge (`rm12_diag`) 🚩 **headline frontier**
- Build the onboard diag path (USB-FFS mode-switch + local reader, or a QRTR DIAG client → localhost TCP for QCSuper `--tcp`); produce GSMTAP pcap; add IMSI-catcher detection heuristics.
- **Done when:** live cellular signaling captured on-device → pcap readable in Wireshark, with recovery. (Even a documented *negative* result is a contribution.)

### M3 — Multi-radio recon (BT/BLE + NFC)
- Expose internal BT into the chroot (`hci_vhci`/`bluebinder`); BLE recon + GATT; NFC read/clone/emulate.
- **Done when:** BLE scan/GATT + NFC tag ops run from the cockpit.

### M4 — Intelligence & autonomy
- NPU-accelerated classifier / smart WIDS (`fastrpc-cdsp`); Grenigotchi extended from Wi‑Fi to multi-radio autonomous hunting.
- **Done when:** on-device model flags at least one attack class live; Grenigotchi farms across ≥2 radios.

### M5 — Side-channels & covert channels *(research track)*
- Sensor side-channels + air-gap covert-channel PoCs (ultrasonic / brightness / thermal).
- **Done when:** ≥1 reproducible PoC each with write-up.

### M6 — Lab, teaching & release
- Reproducible target range (consider `DEVBOY_AVF` for on-device targets); coach lessons for every capability; packaged release + docs.
- **Done when:** a fresh device reaches full capability from a documented, repeatable install.

---

## 7. Horizons — beyond onboard RF (later phases)

Onboard RF (Phase 1) is where we start. These layers are deliberately deferred, not dropped — several are already solved in your other projects and bolt on. Order is roughly sequential; each is independent.

### H1 — Peripheral RF expansion *(largely solved elsewhere; easy bolt-on)*
- USB Wi‑Fi adapter over OTG → rock-solid dual-radio **evil twin**, **WPA‑Enterprise credential capture** (eaphammer / hostapd‑wpe), KARMA/MANA — internal radio runs recon at the same time.
- SDR (RTL‑SDR / HackRF) over OTG → the whole sub‑6 GHz spectrum: 433/315 MHz remotes, ADS‑B, LoRa/IoT, GSM/LTE analysis, GPS.

### H2 — Device-as-a-weapon (USB gadget)
- BadUSB / HID keystroke injection, **USB‑Ethernet dropbox + Responder/NTLM‑relay**, serial / mass-storage — P4wnP1-class, using the phone's own USB controller. *(Feasibility: confirm USB gadget/configfs support on this kernel.)*

### H3 — Unified cockpit + AI-agent brain
- One web console (PIP‑RF, from `rtwo-rf-ops`) across every radio, with a live correlated timeline.
- `Grenulus` / Athena (your AI offensive-security agent) as the operator brain that drives the harness.

### H4 — Autonomy everywhere
- `Grenigotchi` extended from Wi‑Fi to **multi-radio autonomous hunting**, with NPU-scored target prioritization.

### H5 — Control plane / product (pocketlab)
- Reproducible device build + pinned tool suite + self-hosted control plane + fleet ops — turn "a hacked phone" into a repeatable, manageable appliance.

### H6 — Portability & fleet
- Generalize the companion-LKM + shim method (`GKI_PORTING_GUIDE.md`, device-agnostic `nh-modern-wifi-shim`) so the stack ports to other rooted GKI phones (rtwo, OP6T, …) and runs as a managed fleet.

### H7 — Research & publishing
- Write up the "firsts" (internal Wi‑Fi 7 CSI/spectral; onboard DIAG on 6.18 / SM8975) — the part that earns other devs' attention. Negative results still count.

---

## 8. Reuse map (existing assets → where they plug in)

| Existing asset | Plugs into |
|---|---|
| `nh-modern-wifi-shim` (airmon-ng/iw/mon-on-off + `svc wifi` bridge) | M0 harness base |
| `Grenigotchi` / `Grenigotchi-Rootless` | M1/M4 autonomy |
| `rtwo-rf-ops` (`hci_vhci`+`bluebinder`, PIP‑RF web console) | M3 BT + cockpit |
| `guide` coach (`op6t_guide.py`) | teaching layer, all phases |
| `rog8-ai-engine` (NPU/fastrpc) | M4 intelligence |
| `kernel-gki-research` + `GKI_PORTING_GUIDE.md` | the LKM method for M1/M2 |
| `Grenulus-CLI` / Athena (AI offsec agent) | cockpit brain (optional) |
| `pocketlab` (build/suite/control-plane vision) | M6 productization |
| **Hermes Pocket**, **squatch** (existing apps) | **integration target** — every M1+ tool folds in; converge to one unified tool (H3/H5) |
| Loukious `vendor_qcom_opensource_wlan` | driver-source reference for M1/M2 |

---

## 9. M1 detail — Wi‑Fi sensing (next design doc)

**Two candidate approaches (to decide in the design doc):**
- **A. Userspace vendor-command path.** Drive the QCA cfg80211 vendor subcommands already present (`__wlan_hdd_cfg80211_peer_cfr_capture_cfg`, the spectral nl80211 path via `convert_spectral_err_code_internal_to_nl`) from a small tool — no new kernel module if the vendor commands are reachable.
- **B. Companion LKM (`rm12_wifi_sense`).** Same pattern as `rm12_mon_inject`: resolve `_target_if_set_spectral_config` / CFR symbols and drive them directly, delivering FFT bins / CFR to userspace.

**Likely plan:** try A first (cheapest), fall back to B if the vendor path is gated. Deliverables: a `sense` subcommand (spectral + CSI), a capture format, and a simple visualizer in the cockpit.

**Open unknowns to resolve during M1:**
- Exact control path (vendor cmd vs. debugfs node `csi_show` vs. LKM hook) and the CSI/CFR output format.
- Whether sensing coexists with the injector vdev (expected yes — both follow vdev0's channel).

---

## 10. Safety, authorization & constraints
- **Authorized targets only** (own hardware / lab). Active RF scoped to owned equipment; passive sensing is read-only.
- **Locked bootloader** → no partition flashing, no driver replacement; temp-root + RAM LKMs only.
- **Never** kill system/UI/camera processes; always restore via `managed`/`reset`/reboot.
- Post-OTA pointer-safety checks before any hook (a vendor driver update must never cause a panic).
- Keep private/local material (assessments, drafts) out of commits.

---

## 11. Open questions / to-confirm
- DIAG routing specifics on this modem (USB-FFS local read vs. QRTR DIAG client) — M2.
- CSI/CFR output format + whether a debugfs node (`csi_show`) is mounted/accessible — M1.
- NPU toolchain for on-device inference from the chroot (`fastrpc-cdsp`) — M4.
- Which covert-channel PoCs are worth formalizing — M5.

---

*Edit this file as the project evolves. Phase order can change; each milestone is designed to deliver standalone value.*
