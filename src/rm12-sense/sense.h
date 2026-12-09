#ifndef SENSE_H
#define SENSE_H

#include <stdint.h>

typedef struct {
    uint64_t ts_ns;
    uint32_t freq_khz;
    uint8_t bw_mhz;
    int8_t noise_dbm;
    uint16_t nbins;
    const int8_t *bins;
} spectral_report;

typedef struct {
    uint64_t ts_ns;
    uint8_t peer[6];
    uint8_t bw_mhz;
    uint8_t nss;
    uint16_t ntones;
    const int16_t *iq; /* I,Q interleaved, 2*ntones*nss */
} csi_report;

#endif /* SENSE_H */
