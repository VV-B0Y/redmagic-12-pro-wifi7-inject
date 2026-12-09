# RedMagic 12 Pro — Wi‑Fi 7 inject / onboard RF platform — agent primer

Read this first, then the artifacts it points to. Don't re-derive what's written here.

## What this project is
Turn a **stock, locked-bootloader** RedMagic 12 Pro into an onboard RF offense + sensing
rig using **temp-root + companion LKMs that hook the untouched vendor Wi‑Fi driver** — no
unlocked bootloader, no custom kernel, no partition flashing. Full vision + phases:
**[docs/ROADMAP.md](docs/ROADMAP.md)** (RF-first; principle 8 "build to converge": every tool
folds into the user's apps **Hermes Pocket / squatch** later — build the seam, defer the merge).

## Device facts
- nubia NX819J, SM8975 "kaanapali", Android 17, kernel **6.18.21-android17-5** (aarch64).
- Wi‑Fi 7 **`qca_cld3_fig_v2`** — a **FullMAC** driver (no mac80211/`ieee80211` debugfs spectral).
- Locked bootloader; **KernelSU temp root**; `kptr_restrict=0` (symbols resolvable).
- Kali NetHunter chroot at **`/data/local/nhsystem/kali-arm64`** (gcc 16.2, make 4.4.1).
- adb serial **9126279100A3** (USB; drops off intermittently — ask the user to re-plug).

## The shim / `.ko` method (how we hook the stock driver)
- Pattern ("helper-as-a-platform"): an LKM resolves stock driver symbols (addresses passed in as
  **hex `charp` module params**), calls into the vendor driver with **`__nocfi`** (ARM64 KCFI),
  and exposes a capability. One LKM per capability.
- Reference LKM: **[kernel/rm12_mon_inject.c](kernel/rm12_mon_inject.c)** — Wi‑Fi monitor+injection.
  Creates a hidden STA **vdev=2** (MAC `02:11:22:33:44:66`) for WMI mgmt-TX injection; monitor via
  `con_mode=4`. Built by [kernel/build.sh](kernel/build.sh).
- Userspace bridges / reuse: `nh-modern-wifi-shim` (airmon-ng/iw/mon on-off + `svc wifi`),
  and scripts in **[scripts/](scripts/)** (`rm12-wifi`, `rm12-wifite`, …). Reuse map: ROADMAP §8.
- Deep history / symbol notes / the clientless-PMKID walls: **[BUILD_AND_RESEARCH_LOG.md](BUILD_AND_RESEARCH_LOG.md)**.

## Build & deploy mechanics (learned the hard way)
- **Build in the Kali chroot**, not on the Windows PC (no host C compiler).
- From Git Bash, prefix device commands with **`MSYS_NO_PATHCONV=1`** or `/data/...` paths get
  mangled to `C:/Program Files/Git/data/...`.
- `adb push` runs as the **unprivileged** shell user and **cannot write root-owned `/data/...`**.
  Stage in `/data/local/tmp/...` then `adb shell 'su -c "cp -r ... /data/local/nhsystem/kali-arm64/..."'`.
- A chroot command via `chroot ... /bin/bash script.sh` runs **non-login** → PATH inherits Android's
  `/system/bin`. **Export PATH** (`/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin`) at
  the top of chroot scripts, or `gcc`/`make` are "not found".
- debugfs is **unmounted** by default; mountable with root (`mount -t debugfs none /sys/kernel/debug`),
  but exposes **no** spectral/CFR nodes — sensing egress is **cld80211 netlink** (`cnss_nl`), not debugfs.

## Hard safety constraints (non-negotiable)
- **Never** bind raw `/data/media/0` into the chroot's `/sdcard` — `bootkali_init`'s `rm -rf` wipes storage.
- **Never** `pkill` system/UI/**camera** processes. Recover via `rm12-wifi` managed/cleanup or reboot.
- Locked BL → RAM-loaded LKMs only; no flashing, no driver replacement. Post-OTA pointer-safety before hooking.
- Authorized / own hardware only. Passive sensing is read-only; no TX to configure sensing.
- Keep private/local files out of commits: `PHONE_SECURITY_ASSESSMENT.md`, `XDA_POST.txt`, and the
  test passphrase. Commit attribution footer: `Co-Authored-By: Claude Opus 4.8 <noreply@anthropic.com>`.

## Current work — M1 Wi‑Fi sensing (`rm12-sense`)
- Spec: [docs/superpowers/specs/2026-12-09-m1-wifi-sensing-design.md](docs/superpowers/specs/2026-12-09-m1-wifi-sensing-design.md)
- Plan: [docs/superpowers/plans/2026-12-09-m1-wifi-sensing.md](docs/superpowers/plans/2026-12-09-m1-wifi-sensing.md)
- **Ledger (resume from here):** `.superpowers/sdd/2026-12-09-m1-wifi-sensing/progress.md`
- Branch **`m1-wifi-sensing`**. Approach: userspace-first — configure spectral + CFR via QCA nl80211
  vendor subcmds (OUI `0x001374`; SPECTRAL_SCAN_START=154, …, PEER_CFR_CAPTURE_CFG=173), stream
  samples over cld80211 netlink; then CSI motion detection. LKM `rm12_wifi_sense` is the fallback.
- Workflow: **freebuff** (free, user-driven TUI) writes the pure-C tasks; **Claude reviews + builds/tests
  in the chroot + verifies on-device**. freebuff can't be driven headless (TUI, segfaults on non-TTY).
- Status: Task 1 (capture core) done+committed; Task 5 (motion) authored by freebuff, pending verify
  (note: draft refs undefined `MAX_TONES` — won't compile as-is).
- **Stage-0 gate (Task 0) = BLOCKED for the pure-userspace spectral path** (commit `2d0ef03`; full
  verdict + all verified constants in [docs/superpowers/specs/2026-12-09-m1-constants.md](docs/superpowers/specs/2026-12-09-m1-constants.md)):
  - PROVEN: nl80211 vendor transport (OUI 0x001374) dispatches (GET_STATUS returns data; bogus subcmd →
    EOPNOTSUPP); **cld80211 family id=37** egress groups joinable from userspace; wlan0 ifidx=56.
  - BLOCKER: `SPECTRAL_SCAN_START` → EPERM, kernel log `ucfg_spectral_control: Spectral feature is disabled`.
    Component flag, **not** userspace-enableable (no `/sys/module` toggle; ini on read-only `/vendor`;
    locked-BL/temp-root ⇒ no driver reload). No FFT egress possible.
  - CFR path UNTESTED: solicited CFR modes TX (violates no-TX rule); passive `TA_RA` RX-only status unconfirmed.
  - Fork (awaiting user): **(1)** LKM `rm12_wifi_sense` fallback (flip the flag / tap the buffer, egress over
    the proven cld80211), **(2)** CFR-first userspace if TX to own AP is authorized, or **(3)** re-scope M1 to
    the host-tested capture+motion core now. Do **not** build Tasks 2–7 against the userspace spectral path.
- `genl` CLI stack-smashes on cld80211 — use libnl `genl_ctrl_resolve`, not the CLI. Build loop: author on PC →
  `adb push /data/local/tmp` → `cp` into chroot `/root/m1build/` → `chroot … /bin/bash script` with PATH exported.
