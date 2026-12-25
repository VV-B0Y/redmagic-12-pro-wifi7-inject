# Changelog

Human-readable summary of each release. The authoritative, longer-form notes live on each
[GitHub Release](https://github.com/VV-B0Y/redmagic-12-pro-wifi7-inject/releases); this
file is the quick in-repo index. See [docs/RELEASING.md](docs/RELEASING.md) for how a
release gets cut.

## [v1.1.4] — 2026-12-25

Fixes a real, verified upstream wifite bug found while auditing whether stock wifite's
own `/hs` handshake captures against this project's authorized test APs were genuine
(they weren't — see below):

- `Handshake.aircrack_handshakes()` in wifite's own
  `wifite/model/handshake.py` decides "is this a real handshake" by checking
  whether `aircrack-ng -b <bssid> <capfile>`'s output contains the substring
  `"potential target"`. On the aircrack-ng version in this environment, `-b`
  suppresses aircrack-ng's per-BSSID `(N handshake)` count entirely — it
  always prints `"1 potential targets"` for any cap file containing that
  BSSID, handshake or not. Verified directly: both a real `(1 handshake)`
  capture and a confirmed `(0 handshake)` capture produced the identical
  `"1 potential targets"` string under `-b`. Result: wifite marked every
  capture of a known BSSID as a "valid handshake" even when it held zero
  EAPOL frames — confirmed against two real on-device captures that were
  not actual handshakes (`tshark -V` showed zero EAPOL packets in one of
  them) but that wifite's own `/hs` output had named as `handshake_*.cap`.
- New `scripts/wifite-handshake-patch.py`: an idempotent, version-guarded
  patch that rewrites `aircrack_handshakes()` to drop `-b`, parse the
  listing-table's own `(N handshake)` count for our BSSID, and only report
  success when `N > 0`. Applied automatically by `rm12-sync-payload` to any
  chroot with a `/opt/wifite-2.8.1` install; a no-op (`ALREADY_PATCHED`) on
  re-sync, and a no-op (`PATTERN_NOT_FOUND`) if the installed wifite's
  source doesn't match the known-buggy signature, so it never corrupts an
  unexpected version.
- Verified end-to-end against the exact files the official installer
  deployed (not a manually-pushed copy): two known false-positive captures
  (one `(0 handshake)` per aircrack-ng, one with zero EAPOL frames per
  `tshark -V`) now both correctly report "does not contain a valid
  handshake"; two independently-confirmed genuine handshakes (one WPA
  4-way, one WPA+PMKID) both still correctly report "contains a valid
  handshake". A second install run confirmed the patch is idempotent
  (`ALREADY_PATCHED`, file unchanged).
- No other behavior changes. Same kernel/driver compatibility target as v1.1.3.

## [v1.1.3] — 2026-12-25

Hardens stock wifite support further, found by a real dual-band stress test
(repeated capture+deauth cycles against two of the user's own authorized APs,
one on each band) rather than a single clean run:

- `aireplay-ng`'s wedge self-heal (added in v1.1.2) could itself corrupt a
  concurrently running `airodump-ng` capture: wifite runs capture and deauth
  in parallel, and the self-heal's full radio reinit (needed when this driver's
  RX genuinely wedges) yanks the interface out from under a capture that's
  already in flight. The shim now checks for a live `airodump-ng` on `wlan0`
  first and skips the reinit in that case, letting the one `aireplay-ng` call
  fail/retry on its own instead of destroying the capture that matters more.
- `rm12-wifi mon` checked `operstate` for "up" before the companion's hidden
  STA vdev had actually associated, so the check could never succeed at that
  point and wasted its whole poll budget doing nothing. Moved the check to
  after the companion load, where it now resolves immediately as designed.
- New `wifite` shim: stock wifite's default wait before (and between) deauths
  is 15s, normally enough slack for this driver's RX reinit (usually 3-7s) but
  not always (observed up to ~45s under heavy back-to-back cycling this
  session). Defaults `--wpadt` to 25s when the caller doesn't set their own,
  so a slow reinit doesn't routinely cost a wasted attack round. A caller's
  own `--wpadt`/`-wpadt` is left untouched.
- `mon-off` (the `iw dev wlan0 set type managed` handler) now skips a full
  radio teardown when another `airodump-ng`/`aireplay-ng`/`hcxdumptool` is
  still using `wlan0` -- a real latent risk even though it turned out not to
  be this session's main cause (that tool's own exit-cleanup bypasses `iw`
  entirely via direct ioctls, invisible to any shell-level shim).
- No other behavior changes. Same kernel/driver compatibility target as v1.1.2.

## [v1.1.2] — 2026-12-25

Fixes stock Kali `wifite` (not `rm12-wifite`, this project's own NetHunter/Stryker shim
layer around it) failing to capture on internal `wlan0`, found by watching a live wifite
run and tracing the near-empty capture to its root cause instead of guessing:

- `airodump-ng`/`aireplay-ng` always probe monitor mode via `SIOCSIWMODE` on start. This
  driver (`qca_cld3_fig_v2`) has no real wireless-extensions monitor-mode support —
  `con_mode=4` is this project's own out-of-band hack — so that ioctl always fails and the
  tools refuse to run outright unless given `--ignore-negative-one`, which every one of
  this project's own capture flows (`rm12-wifi`) already passes. Stock `wifite` has no idea
  this driver needs it. New `airodump-ng`/`aireplay-ng` shims (alongside the existing `iw`/
  `airmon-ng`/`hcxdumptool` ones) auto-inject the flag when a caller doesn't pass it.
- Both tools also bounce `wlan0` down/up on exit, and as part of that cleanup often run
  `iw dev wlan0 set type managed` — which this project's own `iw` shim honors by fully
  reverting `con_mode` back to 0. A multi-phase tool like wifite (scan → PMKID → handshake
  capture, each its own `airodump-ng`/`aireplay-ng` call) can have an early phase silently
  break the radio for every phase after it, even though the session "started" cleanly. The
  new shims check both `con_mode` and interface operstate before every call and force a
  fresh reinit when either looks wrong, not just the narrower "still con_mode=4 but wedged"
  case the existing `airmon-ng` shim already handled.
- Verified end-to-end on-device: a clean passive scan captured real APs with zero ioctl
  errors, and a targeted capture + deauth against a real AP produced a genuine, complete,
  `aircrack-ng`-verified 4-way handshake — through the exact raw `airodump-ng`/`aireplay-ng`
  call pattern stock wifite uses, with no flags added by the caller.
- No other behavior changes. Same kernel/driver compatibility target as v1.1.1.

## [v1.1.1] — 2026-12-24

Bugfix patch, found by actually running a clean uninstall → reinstall cycle on the real
device instead of trusting the scripts:

- `rm12-sync-payload`'s host-bin install step never actually copied `rf-triage` to
  `/data/adb/ksu/bin/` despite it being bundled in every release zip and hardcoding that
  exact path itself — it could never have worked from a fresh install. Fixed.
- `uninstall.sh` had its own hand-maintained file list that had drifted from
  `rm12-sync-payload`'s `HOST_MANAGED`/`CHROOT_MANAGED` — it missed removing
  `rm12-mon-watchdog` from the host, and `iw`/`airmon-ng`/`hcxdumptool` from both chroots
  on uninstall. `uninstall.sh` now derives its cleanup list from `sync_payload.sh` directly
  instead of keeping its own copy, so the two can't drift apart again.
- No other behavior changes. Same kernel/driver compatibility target as v1.1.

## [v1.1] — 2026-12-24

Builds on v1.0's verified dual-band monitor + raw 802.11 TX. Adds:

- External USB Wi-Fi adapters, prebuilt (`rm12-usbwifi`) — MT7612U (`mt76x2u`), AR9271
  (`ath9k_htc`), and a ported RTL8812AU (`88XXau`); monitor RX + injection TX verified on
  all three, with clean hot-swap between them. Driver `.ko` + firmware ship prebuilt in
  the zip, no on-device build step.
- Guided handshake hunt workflow (`rm12-wifite` / `rfctl` → `[a]`) — scan, ranked target
  table, pick targets, deauth-assist + capture + crack, with decoupled opt-in auto-crack.
- Non-interactive orchestrator (`rm12-auto`) for scripted/scheduled runs.
- Stryker / NetHunter hardening — scoped one-shot restore watchdog, chroot storage-wipe
  fix, orphan-shim pruning on resync.
- Optional offline capture triage (`rf-triage`) via the local on-device NPU.

## [v1.0] — 2026-12-13

First public release. Verified 2-way dual-band (2.4 GHz & 5 GHz) monitor mode + raw
802.11 TX on the internal radio, on a locked bootloader with KernelSU LKM temp-root.
Includes in-kernel live frequency tracking, tunable `tx_max_fps`, post-OTA `self_peer`
safety check, `nsenter` chroot Android Wi-Fi control, stale-FUSE auto-heal, and `rfctl`
interactive playbooks.

[v1.1.4]: https://github.com/VV-B0Y/redmagic-12-pro-wifi7-inject/releases/tag/v1.1.4
[v1.1.3]: https://github.com/VV-B0Y/redmagic-12-pro-wifi7-inject/releases/tag/v1.1.3
[v1.1.2]: https://github.com/VV-B0Y/redmagic-12-pro-wifi7-inject/releases/tag/v1.1.2
[v1.1.1]: https://github.com/VV-B0Y/redmagic-12-pro-wifi7-inject/releases/tag/v1.1.1
[v1.1]: https://github.com/VV-B0Y/redmagic-12-pro-wifi7-inject/releases/tag/v1.1
[v1.0]: https://github.com/VV-B0Y/redmagic-12-pro-wifi7-inject/releases/tag/v1.0
