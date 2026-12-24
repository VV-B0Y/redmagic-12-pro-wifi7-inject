# Changelog

Human-readable summary of each release. The authoritative, longer-form notes live on each
[GitHub Release](https://github.com/VV-B0Y/redmagic-12-pro-wifi7-inject/releases); this
file is the quick in-repo index. See [docs/RELEASING.md](docs/RELEASING.md) for how a
release gets cut.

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

[v1.1]: https://github.com/VV-B0Y/redmagic-12-pro-wifi7-inject/releases/tag/v1.1
[v1.0]: https://github.com/VV-B0Y/redmagic-12-pro-wifi7-inject/releases/tag/v1.0
