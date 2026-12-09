# M1 Onboard Wi‑Fi Sensing (`rm12-sense`) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build `rm12-sense`, a userspace tool that configures the RedMagic 12 Pro's internal Wi‑Fi 7 radio for spectral + CFR/CSI capture via QCA nl80211 vendor commands, streams samples over cld80211 netlink, and derives a live motion/presence signal.

**Architecture:** A thin C CLI over a reusable core (config / capture / detect). Control = QCA vendor subcmds (`nlvendor`); egress = cld80211 generic‑netlink (`cldrx`). Pure‑logic modules (TLV parsers, capture codec, motion metric) are host‑unit‑tested against on‑device fixtures; netlink/firmware glue is verified on‑device. The LKM fallback is out of scope unless Task 0 (Stage‑0 egress proof) fails.

**Tech Stack:** C11, libnl‑3 / libnl‑genl‑3, GNU Make; built and run in the Kali NetHunter chroot (arm64). Python3 + matplotlib for the visualizer.

**Spec:** [docs/superpowers/specs/2026-12-09-m1-wifi-sensing-design.md](../specs/2026-12-09-m1-wifi-sensing-design.md)

## Global Constraints

- Locked bootloader; temp‑root (KernelSU) + RAM‑only — no partition writes, no driver replacement.
- Userspace‑first; **no persistent LKM in M1**.
- Authorized / own hardware only; passive sensing; **no TX to configure sensing**.
- Never kill system/UI/**camera** processes; restore via `rm12-wifi reset` / reboot.
- **Build to converge:** reusable core + **line‑delimited JSON events** on stdout + **stable binary capture formats**; the visualizer is one consumer, never the only entry point. **No integration/merge work in M1.**
- Deploy like `rm12-wifite` (`/usr/local/bin`, `/data/adb/ksu/bin`, module payload).
- QCA vendor OUI = `0x001374`. `kptr_restrict = 0` confirmed. Build and run inside the Kali chroot.

## Review Focus

- **Starved CFR cadence** (little ambient traffic): motion update must emit an `insufficient‑samples` state, never hang or divide by zero. → Task 5 test `test_motion_starved`.
- **Truncated/malformed netlink payload**: parsers reject the record and continue; no OOB read, no crash. → Task 2 test `test_spectral_parse_truncated`, Task 4 test `test_cfr_parse_truncated`.
- **stop/restore after a mid‑capture crash**: radio returned to normal (spectral + CFR disabled), no stuck state. → Task 3 step verifies `rm12-sense stop` is idempotent and `status` reports clean.
- **Tone‑count / bandwidth variants** (EHT vs HE fallback, unexpected `ntones`): CSI decode handles the declared tone count or flags `unsupported` cleanly. → Task 4 test `test_cfr_parse_he_fallback`.
- **Baseline captured while moving**: threshold must not permanently kill detection; `motion_baseline_finalize` clamps to sane bounds and `recalibrate` is exposed. → Task 5 test `test_motion_baseline_bounds`.

---

### Task 0: Stage‑0 egress proof & constant discovery (on‑device — GATE)

**Goal:** Prove the userspace path works and capture the exact constants later tasks depend on. If this fails, stop and re‑plan for the hybrid/LKM egress (separate effort).

**Files:**
- Create: `src/rm12-sense/fixtures/README.md` (provenance of captured fixtures)
- Create: `src/rm12-sense/fixtures/spectral_fft.bin` (one raw FFT event, from device)
- Create: `docs/superpowers/specs/2026-12-09-m1-constants.md` (discovered constants)

**Interfaces (Produces — every later task consumes these):**
- `SPECTRAL_SCAN_START` / `SPECTRAL_SCAN_CONFIG` vendor subcmd ids + nested attr ids
- `PEER_CFR_CAPTURE_CFG` vendor subcmd id + nested attr ids
- cld80211 genl **family name** + **multicast group name/id** carrying FFT/CFR
- Wi‑Fi interface name (`wlan0`) and the FFT event TLV header layout

- [ ] **Step 1:** In the chroot, locate the QCA headers (qcacld‑3.0 / qca‑wifi‑host‑cmn) matching the resolved symbols; extract the spectral + CFR vendor subcmd ids and attribute enums. Record them in `2026-12-09-m1-constants.md`. If headers are absent, derive from `cnss_diag` strings + the Loukious `vendor_qcom_opensource_wlan` reference (reuse map).
- [ ] **Step 2:** Write a throwaway probe (scratchpad, not committed) that connects nl80211 and sends `SPECTRAL_SCAN_START` on `wlan0`.
- [ ] **Step 3:** Run on device; **Expected:** command accepted (no `-EOPNOTSUPP`/`-EINVAL`). If rejected, try `wpa_cli VENDOR 0x1374 <subcmd>` as the alternate sender and record which works.
- [ ] **Step 4:** Subscribe to the cld80211 group; capture ≥1 FFT event; write raw bytes to `fixtures/spectral_fft.bin`. **Expected:** ≥1 event within a few seconds on an active channel.
- [ ] **Step 5 (GATE):** Record the verdict in the constants doc: **userspace confirmed** (proceed) or **blocked** (stop, re‑plan hybrid/LKM). Commit the fixtures + constants doc + fixtures README.

```bash
git add src/rm12-sense/fixtures docs/superpowers/specs/2026-12-09-m1-constants.md
git commit -m "feat(m1): Stage-0 egress proof + discovered sensing constants"
```

---

### Task 1: Project scaffold + capture core

**Files:**
- Create: `src/rm12-sense/Makefile` (targets: `all`, `test`; arm64, `-std=c11 -Wall -Wextra`; links `libnl-3 libnl-genl-3`)
- Create: `src/rm12-sense/sense.h` (shared types below)
- Create: `src/rm12-sense/capture.c`, `src/rm12-sense/capture.h`
- Create: `src/rm12-sense/tests/runner.h` (tiny assert-based runner), `src/rm12-sense/tests/test_capture.c`

**Interfaces (Produces):**
```c
/* sense.h */
typedef struct { uint64_t ts_ns; uint32_t freq_khz; uint8_t bw_mhz; int8_t noise_dbm;
                 uint16_t nbins; const int8_t *bins; } spectral_report;
typedef struct { uint64_t ts_ns; uint8_t peer[6]; uint8_t bw_mhz; uint8_t nss;
                 uint16_t ntones; const int16_t *iq; /* I,Q interleaved, 2*ntones*nss */ } csi_report;

/* capture.h */
typedef struct cap cap_t;
cap_t *cap_open(const char *path, int as_csv);          /* NULL on error */
int    cap_write_spectral(cap_t *c, const spectral_report *r);  /* 0 ok */
int    cap_write_csi(cap_t *c, const csi_report *r);
void   cap_emit_json_spectral(FILE *out, const spectral_report *r);
void   cap_emit_json_csi(FILE *out, const csi_report *r);
void   cap_close(cap_t *c);
```

- [ ] **Step 1: Write failing test** `tests/test_capture.c`:
```c
void test_capture_roundtrip(void){
  int8_t bins[4]={-10,-20,-30,-40};
  spectral_report r={.ts_ns=123,.freq_khz=5180000,.bw_mhz=80,.noise_dbm=-96,.nbins=4,.bins=bins};
  cap_t *c=cap_open("/tmp/t.bin",0); ASSERT(c); ASSERT(cap_write_spectral(c,&r)==0); cap_close(c);
  spectral_report g; int8_t gb[4];
  ASSERT(cap_read_spectral("/tmp/t.bin",&g,gb,4)==0);
  ASSERT(g.freq_khz==5180000 && g.nbins==4 && gb[0]==-10 && gb[3]==-40);
}
void test_capture_json(void){ /* cap_emit_json_spectral writes one line containing "\"freq_khz\":5180000" */ }
```
- [ ] **Step 2:** Run `make -C src/rm12-sense test` → **FAIL** (undefined `cap_*`).
- [ ] **Step 3:** Implement `cap_*` and a test‑only `cap_read_spectral(path, out, binbuf, bincap)` in `capture.c`. Binary format: little‑endian fixed header per record (magic, type, the struct scalars, `nbins`/`ntones`), then the bin/IQ array. JSON: one object per line.
- [ ] **Step 4:** Run `make -C src/rm12-sense test` → **PASS**.
- [ ] **Step 5: Commit** `feat(m1): capture core (binary + CSV + JSON) with roundtrip tests`.

---

### Task 2: Spectral config builder + FFT parser

**Files:**
- Create: `src/rm12-sense/spectral.c`, `src/rm12-sense/spectral.h`
- Create: `src/rm12-sense/tests/test_spectral.c` (uses `fixtures/spectral_fft.bin`)

**Interfaces (Consumes:** Task 0 constants, `sense.h`. **Produces:**
```c
typedef struct { uint16_t freq_mhz; uint8_t bw_mhz; uint16_t fft_size; uint8_t period; } spectral_cfg;
int spectral_config_build(struct nl_msg *m, const spectral_cfg *cfg);  /* fill vendor nested attrs */
int spectral_parse_event(const void *buf, size_t len, spectral_report *out, int8_t *binbuf, size_t bincap); /* 0 ok, <0 reject */
```)

- [ ] **Step 1: Write failing tests** `test_spectral.c`:
```c
void test_spectral_parse_fixture(void){ /* load fixtures/spectral_fft.bin → parse → nbins>0, freq_khz within band, noise_dbm<0 */ }
void test_spectral_parse_truncated(void){ /* feed first 4 bytes → returns <0, writes nothing past binbuf */ }
```
- [ ] **Step 2:** `make test` → **FAIL**.
- [ ] **Step 3:** Implement `spectral_parse_event` (decode the TLV header from the constants doc; bounds‑check `nbins` against `len` and `bincap` before copying) and `spectral_config_build`.
- [ ] **Step 4:** `make test` → **PASS**.
- [ ] **Step 5: Commit** `feat(m1): spectral config builder + FFT parser`.

---

### Task 3: cld80211 receiver + `rm12-sense spectral` (device‑verified)

**Files:**
- Create: `src/rm12-sense/cldrx.c`, `src/rm12-sense/cldrx.h`, `src/rm12-sense/nlvendor.c`, `src/rm12-sense/nlvendor.h`
- Create: `src/rm12-sense/main.c` (CLI: `spectral|csi|motion|stop|status`, `--iface`, `--out`, `--json`)

**Interfaces (Produces:**
```c
typedef struct nlv nlv_t;  int nlv_open(nlv_t**, const char *iface);
int nlv_send_vendor(nlv_t*, uint32_t oui, uint32_t subcmd, struct nl_msg *attrs);
typedef struct cld cld_t; int cld_open(cld_t**);  /* joins the Task 0 group */
int cld_recv(cld_t*, void *buf, size_t cap, int timeout_ms);  /* payload len, 0 timeout, <0 err */
int cmd_spectral_stop(nlv_t*);  /* idempotent disable */
```)

- [ ] **Step 1:** Implement `nlvendor` (resolve nl80211 family + ifindex, send vendor msg) and `cldrx` (connect cld80211 family, join group).
- [ ] **Step 2:** Wire `main.c spectral`: build+send config via `nlvendor`, loop `cld_recv` → `spectral_parse_event` → `cap_write_spectral` + (if `--json`) `cap_emit_json_spectral`.
- [ ] **Step 3: Device verify:** on an active 5 GHz channel, run `rm12-sense spectral --json --out /sdcard/spec.bin`. **Expected:** JSON FFT lines stream; capture file grows; noise floor + bins plausible.
- [ ] **Step 4: Restore verify:** `rm12-sense stop` then `status` → spectral disabled, radio normal; run `stop` twice → idempotent, no error. Confirm `rm12-wifi` still works.
- [ ] **Step 5: Commit** `feat(m1): cld80211 receiver + live spectral capture CLI`.

---

### Task 4: CFR config + CSI parser + `rm12-sense csi` (device‑verified)

**Files:**
- Create: `src/rm12-sense/cfr.c`, `src/rm12-sense/cfr.h`
- Create: `src/rm12-sense/tests/test_cfr.c` (uses a CFR fixture captured in Step 3 below)

**Interfaces (Consumes** Task 0/1/3. **Produces:**
```c
typedef struct { uint8_t peer[6]; uint8_t mode; uint8_t bw_mhz; } cfr_cfg;  /* non-assoc capable */
int cfr_config_build(struct nl_msg *m, const cfr_cfg *cfg);
int cfr_parse_event(const void *buf, size_t len, csi_report *out, int16_t *iqbuf, size_t iqcap); /* 0 ok, <0 reject/unsupported */
```)

- [ ] **Step 1: Capture a CFR fixture:** send `PEER_CFR_CAPTURE_CFG`, grab one CFR event → `fixtures/cfr_event.bin` (commit in this task).
- [ ] **Step 2: Write failing tests** `test_cfr.c`:
```c
void test_cfr_parse_fixture(void){ /* ntones in {242,484,996,...}; iq length == 2*ntones*nss */ }
void test_cfr_parse_truncated(void){ /* short buffer → <0, no OOB */ }
void test_cfr_parse_he_fallback(void){ /* a record with an HE tone count still decodes or returns the 'unsupported' sentinel, not a crash */ }
```
- [ ] **Step 3:** `make test` → **FAIL**; implement `cfr_parse_event` (bounds‑check `ntones`/`nss` vs `len` and `iqcap`; map tone count → bandwidth; sentinel for unknown) and `cfr_config_build`; `make test` → **PASS**.
- [ ] **Step 4: Device verify:** `rm12-sense csi --json` against a known peer (own AP/phone). **Expected:** CSI records stream; amplitude varies when you wave a hand near the link.
- [ ] **Step 5: Commit** `feat(m1): CFR config + CSI parser + live CSI capture CLI`.

---

### Task 5: Motion detection + `rm12-sense motion` (device walk‑test)

**Files:**
- Create: `src/rm12-sense/motion.c`, `src/rm12-sense/motion.h`
- Create: `src/rm12-sense/tests/test_motion.c`

**Interfaces (Consumes** `csi_report`. **Produces:**
```c
typedef struct motion_state motion_state;
void   motion_init(motion_state*, int window, double alpha);
void   motion_baseline_add(motion_state*, const csi_report*);
void   motion_baseline_finalize(motion_state*);        /* clamps threshold to sane bounds */
double motion_update(motion_state*, const csi_report*, int *is_motion, int *have_signal);
```)

Algorithm (not determined by the signature): per selected subcarrier `k` (drop DC/null + edge tones), maintain a sliding window `W` of `|H_k|`; `score = mean_k stddev_W(|H_k|) / baseline_mean`; `is_motion = score > 1 + alpha` where the threshold floor/ceiling come from the static baseline. `have_signal=0` when fewer than `W` samples arrived in the window (starved cadence).

- [ ] **Step 1: Write failing tests** `test_motion.c`:
```c
void test_motion_still_vs_moving(void){ /* synthetic: flat |H| → is_motion=0; injected variance → is_motion=1 */ }
void test_motion_starved(void){ /* <W samples → have_signal=0, no div-by-zero */ }
void test_motion_baseline_bounds(void){ /* baseline built from noisy/moving data → threshold still within [lo,hi], detection not dead */ }
```
- [ ] **Step 2:** `make test` → **FAIL**.
- [ ] **Step 3:** Implement `motion.c` per the algorithm; expose `motion` subcommand in `main.c` with a `--calibrate <secs>` baseline phase then live `score`+indicator as JSON; add `recalibrate` on signal/`--recalibrate`.
- [ ] **Step 4:** `make test` → **PASS**.
- [ ] **Step 5: Device walk‑test:** calibrate empty room, then walk → indicator flips to motion; stand still → returns to no‑motion. Record the achievable captures/sec and note the cadence floor in `docs/rm12-sense-formats.md`.
- [ ] **Step 6: Commit** `feat(m1): CSI motion/presence detection + motion CLI`.

---

### Task 6: Minimal visualizer

**Files:**
- Create: `viz/rm12-sense-viz.py` (reads the JSON event stream on stdin or a capture file)

- [ ] **Step 1:** Implement three views fed by the JSON stream: spectral line/waterfall, CSI amplitude/phase per subcarrier, and a motion score+indicator strip. matplotlib; no cockpit.
- [ ] **Step 2: Manual verify:** `rm12-sense spectral --json | python3 viz/rm12-sense-viz.py` renders live; same for `csi` and `motion`.
- [ ] **Step 3: Commit** `feat(m1): minimal standalone visualizer (JSON consumer)`.

---

### Task 7: Integrate into rm12 menu + deploy + docs

**Files:**
- Create: `scripts/rm12-sense` (wrapper: finds the binary, `start|stop|status`, launches viz)
- Create: `docs/rm12-sense-formats.md` (binary + JSON schemas, cadence floor, usage)
- Modify: `scripts/rm12-wifi` (add a `sense` menu entry) — follow the existing menu pattern
- Modify: `kernel/build.sh` or a deploy script — push binary + wrapper + viz like `rm12-wifite` (`/usr/local/bin`, `/data/adb/ksu/bin`, module payload)

- [ ] **Step 1:** Write `scripts/rm12-sense` wrapper + `docs/rm12-sense-formats.md`; add the `sense` entry to the rm12 menu matching the existing style.
- [ ] **Step 2:** Add deploy steps mirroring `rm12-wifite`'s three locations.
- [ ] **Step 3: Device verify:** from a clean shell, launch via the menu; `spectral`, `csi`, `motion` all run; `stop` restores.
- [ ] **Step 4:** Update ROADMAP §3/§11 (`csi_show` correction) and mark M1 scope = spectral + CSI + motion.
- [ ] **Step 5: Commit** `feat(m1): rm12-sense menu integration, deploy, and format docs`.

---

## Notes for the executor
- **Task 0 is a hard gate.** Do not build Tasks 2–7 against assumed constants; use the ones Task 0 recorded. If Task 0 says *blocked*, stop and raise the hybrid/LKM re‑plan.
- Device work runs in the Kali chroot over adb with `MSYS_NO_PATHCONV=1` for any `adb push`/device path from Git Bash.
- Keep the test passphrase and any private material out of commits. Attribution: `Co-Authored-By: Claude Opus 4.8 <noreply@anthropic.com>`.
