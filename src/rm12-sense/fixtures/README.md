# rm12-sense capture fixtures — provenance

Fixtures here are real on-device capture bytes, used by the host unit tests so parser
logic can be tested without the radio. Each entry records how it was produced.

## spectral_fft.bin — NOT CAPTURED (Stage-0 gate blocked)

The Stage-0 egress proof (2026-12-09) found the spectral component **disabled in firmware**
on this device: `SPECTRAL_SCAN_START` returns EPERM and the kernel log reports
`ucfg_spectral_control: Spectral feature is disabled`. It is not userspace-enableable under
the locked-bootloader / temp-root / read-only-`/vendor` constraints (no module-param toggle,
no driver reload). So no raw FFT event could be captured.

Full verdict, evidence, and all discovered constants:
[docs/superpowers/specs/2026-12-09-m1-constants.md](../../../docs/superpowers/specs/2026-12-09-m1-constants.md).

When the egress path is unblocked (LKM fallback, or an authorized CFR path), capture one raw
cld80211 payload here and record the probe command + date in this file.
