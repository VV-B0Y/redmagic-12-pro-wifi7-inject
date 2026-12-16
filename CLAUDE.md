# REDMAGIC 12 Pro WiFi inject — agent instructions

Read this first. Do not re-derive it from chat history.

## What this is
- Internal monitor mode + packet injection on J's personal REDMAGIC 12 Pro (NX819J), confirmed Dec 13–14, 2026.
- Companion LKM `rm12_mon_inject.ko` + KernelSU temp root. Stock `qca_cld3_fig_v2.ko` driver untouched. Android 17 GKI 6.18.21.
- Verified: `aireplay-ng -9` "Injection is working!" on 2.4 GHz ch6 and 5 GHz ch161, tx_err=0, managed Wi-Fi restore ~3s, 6 GHz regulatory domain confirmed on hardware.

## Hard rules — state them exactly this way
- **Bootloader is still LOCKED. This is not an unlock. Never claim unlock.**
- After reboot, temp root + `rm12-init` must be re-run.
- No blind OTAs: ZTE updates can burn fuses / patch EDL and permanently kill future unlock ability. System updater stays frozen on J's personal unit.
- REDMAGIC does not support unlocking/rooting; it voids warranty. Say so in user-facing docs.
- Work in a reviewable branch/PR. **Never push to main or merge without J's say.**
- No IMEIs, serials, MACs, BSSIDs, IPs, or Wi-Fi keys in code, docs, screenshots, or commits. Black-bar redactions, EXIF stripped.
- Plain human writing. No AI buzzwords.

## Workflow (token discipline)
- Point at files, don't dump them. Read only what the task needs.
- One concern per PR; plan before code on anything big.
- Claims need a test result on the exact device/build: band, channel, command, output. Separate verified from inferred, always.
- Every PR gets a **Verify locally** section with exact on-device steps and pass/fail criteria.
- Keep return/eBay/sellout business threads out of this repo and its docs.

## Known state (update this section, don't append history)
- No confirmed public bootloader-unlock method for the 12 Pro as of Nov 17, 2026 check. Re-verify before claiming otherwise.
- Tracker lives outside the repo (Muse space `redmagic-12-pro-inject`).
