/* SPDX-License-Identifier: GPL-2.0 */
/*
 * KCFI trampoline for the CFR egress sink.
 *
 * The stock qca_cld3_fig_v2 driver delivers each CFR record through a
 * KCFI-checked indirect branch in tgt_cfr_info_send:
 *
 *     ldur w16, [x8, #-4]          ; type id stored just before the callee
 *     movk w17, #0x648b            ; expected id = 0xcd76648b
 *     movk w17, #0xcd76, lsl #16
 *     cmp  w16, w17
 *     b.eq 1f ; brk #0x8228        ; trap on mismatch
 *  1: blr  x8                      ; call sink
 *
 * So the 4 bytes immediately before our entry MUST equal 0xcd76648b, and the
 * entry itself must be a BTI "c" landing pad (it is reached by an indirect
 * call). We then tail-call the C handler, forwarding x0..x3 unchanged and
 * leaving x30 (the return address back into the driver) untouched, so the
 * driver's post-call cleanup (free of the staging buffer) runs normally.
 *
 * Register contract at entry (from the driver's call site):
 *     x0 = u8   tag    (*(pcfr + 864))
 *     x1 = u32  cookie (*(pcfr + 868))
 *     x2 = void*buf    (head+data+tail, concatenated into one buffer)
 *     x3 = u32  len    (total length of buf)
 */

	.section .text, "ax", %progbits
	.balign 4
	.long   0xcd76648b                      /* KCFI type id -> sits at (entry - 4) */
	.globl  rm12_cfr_sink_tramp
	.type   rm12_cfr_sink_tramp, %function
rm12_cfr_sink_tramp:
	bti     c                               /* indirect-call landing pad */
	b       rm12_cfr_sink_record            /* tail call; x0..x3 and x30 preserved */
	.size   rm12_cfr_sink_tramp, . - rm12_cfr_sink_tramp
