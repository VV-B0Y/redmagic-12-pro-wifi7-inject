#include "capture.h"
#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define CAPTURE_MAGIC 0x524D3153U  /* "RM1S" */
#define REC_TYPE_SPECTRAL 0x01U
#define REC_TYPE_CSI 0x02U

typedef struct {
    uint32_t magic;
    uint8_t type;
    uint8_t bw_mhz;
    int8_t noise_dbm;
    uint16_t nbins;      /* for spectral: number of bins */
    uint16_t ntones;     /* for CSI: number of tones */
    uint32_t freq_khz;   /* spectral: frequency in kHz */
    uint64_t ts_ns;      /* timestamp in nanoseconds */
    uint8_t peer[6];     /* CSI: peer MAC */
    uint8_t nss;         /* CSI: number of space streams */
} capture_hdr;

struct cap {
    FILE *f;
    int as_csv;
};

cap_t *cap_open(const char *path, int as_csv) {
    if (!path) return NULL;
    FILE *f = fopen(path, as_csv ? "w" : "wb");
    if (!f) return NULL;
    cap_t *c = malloc(sizeof(*c));
    if (!c) { fclose(f); return NULL; }
    c->f = f;
    c->as_csv = as_csv;
    return c;
}

static int write_hdr(cap_t *c, const capture_hdr *hdr) {
    if (c->as_csv) return 0;
    if (fwrite(hdr, sizeof(*hdr), 1, c->f) != 1) return -1;
    return 0;
}

int cap_write_spectral(cap_t *c, const spectral_report *r) {
    if (!c || !r || !r->bins) return -1;
    capture_hdr hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = CAPTURE_MAGIC;
    hdr.type = REC_TYPE_SPECTRAL;
    hdr.bw_mhz = r->bw_mhz;
    hdr.noise_dbm = r->noise_dbm;
    hdr.nbins = r->nbins;
    hdr.ntones = 0;
    hdr.freq_khz = r->freq_khz;
    hdr.ts_ns = r->ts_ns;
    if (write_hdr(c, &hdr) != 0) return -1;
    if (!c->as_csv) {
        if (fwrite(r->bins, 1, r->nbins, c->f) != (size_t)r->nbins) return -1;
    } else {
        for (uint16_t i = 0; i < r->nbins; i++) {
            if (fprintf(c->f, "%d,", (int)r->bins[i]) < 0) return -1;
        }
    }
    return 0;
}

int cap_write_csi(cap_t *c, const csi_report *r) {
    if (!c || !r || !r->iq) return -1;
    capture_hdr hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = CAPTURE_MAGIC;
    hdr.type = REC_TYPE_CSI;
    hdr.bw_mhz = r->bw_mhz;
    hdr.ntones = r->ntones;
    hdr.nbins = 0;
    hdr.nss = r->nss;
    memcpy(hdr.peer, r->peer, sizeof(hdr.peer));
    hdr.ts_ns = r->ts_ns;
    if (write_hdr(c, &hdr) != 0) return -1;
    if (!c->as_csv) {
        size_t iq_elems = (size_t)2 * r->ntones * r->nss;
        if (fwrite(r->iq, sizeof(int16_t), iq_elems, c->f) != iq_elems) return -1;
    } else {
        size_t iq_elems = (size_t)2 * r->ntones * r->nss;
        for (size_t i = 0; i < iq_elems; i++) {
            if (fprintf(c->f, "%d,", (int)r->iq[i]) < 0) return -1;
        }
    }
    return 0;
}

void cap_emit_json_spectral(FILE *out, const spectral_report *r) {
    if (!out || !r) return;
    fprintf(out, "{");
    fprintf(out, "\"ts_ns\":%" PRIu64 ",", r->ts_ns);
    fprintf(out, "\"freq_khz\":%" PRIu32 ",", r->freq_khz);
    fprintf(out, "\"bw_mhz\":%u,", (unsigned)r->bw_mhz);
    fprintf(out, "\"noise_dbm\":%d,", (int)r->noise_dbm);
    fprintf(out, "\"nbins\":%u,", (unsigned)r->nbins);
    fprintf(out, "\"bins\":[");
    for (uint16_t i = 0; i < r->nbins; i++) {
        if (i > 0) fputc(',', out);
        fprintf(out, "%d", (int)r->bins[i]);
    }
    fprintf(out, "]}");
}

void cap_emit_json_csi(FILE *out, const csi_report *r) {
    if (!out || !r) return;
    fprintf(out, "{");
    fprintf(out, "\"ts_ns\":%" PRIu64 ",", r->ts_ns);
    fprintf(out, "\"peer\":\"");
    for (int i = 0; i < 6; i++) {
        if (i > 0) fputc(':', out);
        fprintf(out, "%02x", (unsigned)r->peer[i]);
    }
    fprintf(out, "\",");
    fprintf(out, "\"bw_mhz\":%u,", (unsigned)r->bw_mhz);
    fprintf(out, "\"nss\":%u,", (unsigned)r->nss);
    fprintf(out, "\"ntones\":%u,", (unsigned)r->ntones);
    fprintf(out, "\"iq\":[");
    size_t iq_elems = (size_t)2 * r->ntones * r->nss;
    for (size_t i = 0; i < iq_elems; i++) {
        if (i > 0) fputc(',', out);
        fprintf(out, "%d", (int)r->iq[i]);
    }
    fprintf(out, "]}");
}

void cap_close(cap_t *c) {
    if (!c) return;
    if (c->f) fclose(c->f);
    free(c);
}

static int read_hdr(FILE *f, capture_hdr *hdr) {
    if (fread(hdr, sizeof(*hdr), 1, f) != 1) return -1;
    if (hdr->magic != CAPTURE_MAGIC) return -1;
    if (hdr->type != REC_TYPE_SPECTRAL) return -1;
    return 0;
}

int cap_read_spectral(const char *path, spectral_report *out,
                      int8_t *binbuf, size_t binbuf_cap) {
    if (!path || !out || !binbuf || binbuf_cap == 0) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    capture_hdr hdr;
    if (read_hdr(f, &hdr) != 0) { fclose(f); return -1; }
    if (hdr.nbins > binbuf_cap) { fclose(f); return -1; }
    size_t n = (size_t)hdr.nbins;
    if (fread(binbuf, 1, n, f) != n) { fclose(f); return -1; }
    out->ts_ns = hdr.ts_ns;
    out->freq_khz = hdr.freq_khz;
    out->bw_mhz = hdr.bw_mhz;
    out->noise_dbm = hdr.noise_dbm;
    out->nbins = hdr.nbins;
    out->bins = binbuf;
    fclose(f);
    return 0;
}
