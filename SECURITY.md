# Security & Responsible Use

## What this is

This repo ships a kernel module and tooling for Wi-Fi monitor mode, raw 802.11 packet
injection, deauthentication, and handshake capture/cracking, plus companion modules for
external USB Wi-Fi adapters. That is offensive/dual-use RF tooling by design — it exists
for authorized penetration testing, security research, and the author's own hardware.

**Only use it against networks and devices you own, or have explicit written authorization
to test.** Unauthorized access to, or disruption of, networks you don't control is illegal
in most jurisdictions regardless of what tooling is used. Nothing here grants, implies, or
substitutes for that authorization.

## Supported state

This is a solo research project, not a maintained product:

- There is **one supported configuration**: the exact kernel build named in the README's
  "Tested Environment" / "Quick Install" (`uname -r` match required). A different kernel
  build is not supported and will not load the prebuilt `.ko` files (safe `insmod`
  vermagic failure, not a crash) — you'd need to rebuild from `kernel/` yourself.
- No warranty, no SLA, no guaranteed response time on issues. Best-effort only.
- The project may go dormant for stretches; see git history for actual activity.

## Reporting a security issue

This is software you run as temp-root on your own device, not a hosted service — most of
the usual "security report" categories (data breach, multi-tenant isolation, etc.) don't
apply. That said, if you find:

- A way this code could **crash or destabilize the kernel** beyond the documented,
  recoverable failure modes (e.g. a path that isn't covered by `rm12-wifi reset` /
  `managed` / reboot),
- A bug that could **brick, wipe, or otherwise damage the device** outside the documented
  hard-safety constraints (see the project's own agent-instructions doc, not published
  here, or just ask),
- Or a real flaw in the vermagic/compatibility checks that could cause a *silent* mismatch
  rather than a safe, loud `insmod` failure,

please open a GitHub Issue describing it (no private disclosure channel exists for this
project — treat anything filed here as public). If it involves a vulnerability in
third-party code bundled under `prebuilt/` (see
[docs/PREBUILT_PROVENANCE.md](docs/PREBUILT_PROVENANCE.md)), please also consider
reporting it upstream to that project, not just here.

## Scope notes

- Firmware blobs and out-of-tree driver sources under `prebuilt/`/`kernel/` are other
  projects' code, built here for convenience — see
  [docs/PREBUILT_PROVENANCE.md](docs/PREBUILT_PROVENANCE.md) for origin and license per
  file. Report driver/firmware-level vulnerabilities upstream as well as here.
- This project does not collect telemetry, phone home, or transmit captured data
  anywhere off-device.
