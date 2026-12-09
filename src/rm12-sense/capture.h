#ifndef CAPTURE_H
#define CAPTURE_H

#include <stdio.h>
#include "sense.h"

typedef struct cap cap_t;

cap_t *cap_open(const char *path, int as_csv);
int    cap_write_spectral(cap_t *c, const spectral_report *r);
int    cap_write_csi(cap_t *c, const csi_report *r);
void   cap_emit_json_spectral(FILE *out, const spectral_report *r);
void   cap_emit_json_csi(FILE *out, const csi_report *r);
void   cap_close(cap_t *c);

/* test-only helper — reads the first record back into `out` using `binbuf`
   (capable of holding `binbuf_cap` int8_t elements) and returns 0 on success,
   negative on error. */
int cap_read_spectral(const char *path, spectral_report *out,
                      int8_t *binbuf, size_t binbuf_cap);

#endif /* CAPTURE_H */
