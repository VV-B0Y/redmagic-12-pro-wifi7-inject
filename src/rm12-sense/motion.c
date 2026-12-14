#include "motion.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Algorithm:
 *   per selected subcarrier k (drop DC/null + edge tones),
 *   maintain a sliding window W of |H_k|;
 *   score = mean_k stddev_W(|H_k|) / baseline_mean;
 *   is_motion = score > 1 + alpha where the threshold floor/ceiling
 *              come from the static baseline.
 *   have_signal = 0 when fewer than W samples arrived in the window.
 */

#define MOTION_MIN_TONES 4  /* sanity floor for kept tones */
#define MOTION_LO_THRESH  1.05  /* floor for threshold: never below 1+small */
#define MOTION_HI_THRESH  5.0   /* ceiling: never permanently kill detection */
#define MOTION_AMPL_MIN   1e-3  /* ignore sub-carriers near zero */

struct motion_state {
    int window;          /* W: sliding window size */
    double alpha;        /* detection sensitivity offset */
    int kept_tones;      /* number of active subcarriers kept after dropping DC/edges */
    int nss;             /* space streams, from last CSI seen */
    int ntones;          /* tones per stream, from last CSI seen */
    double *baseline;    /* [kept_tones] mean amplitude per kept tone from baseline phase */
    double baseline_mean;/* overall baseline mean (clamped) for scoring */
    double *buf;         /* ring buffer: window * kept_tones amplitudes */
    int head;            /* next write position in ring */
    int count;           /* total samples added (for starved detection) */
};

/* Identify kept tone indices: drop DC (index 0 of each stream), drop edge tones,
   and flatten across streams. Returns number of kept tones. */
static int compute_kept_tones(int ntones, int nss, int *map) {
    int kept = 0;
    /* For each stream, we have ntones subcarriers. Drop first (DC) and last
       (edge/guard). Keep the middle. With typical HE/EHT, that's a reasonable
       subset. */
    for (int s = 0; s < nss; s++) {
        for (int t = 1; t < ntones - 1; t++) {
            map[kept++] = s * ntones + t;  /* index into full IQ array: stream* ntones + tone */
        }
    }
    return kept;
}

void motion_init(motion_state *m, int window, double alpha) {
    memset(m, 0, sizeof(*m));
    m->window = window > 0 ? window : 8;
    m->alpha  = alpha >= 0.0 ? alpha : 0.0;
    m->baseline = NULL;
    m->buf      = NULL;
    m->baseline_mean = 0.0;
}

/* Amplitude per kept tone from a CSI report. iq is interleaved I,Q, length
   2*ntones*nss. */
static void compute_amplitudes(const csi_report *r, double *out) {
    int n = r->ntones * r->nss;
    for (int i = 0; i < n; i++) {
        double I = (double)r->iq[2 * i];
        double Q = (double)r->iq[2 * i + 1];
        out[i] = sqrt(I * I + Q * Q);
    }
}

void motion_baseline_add(motion_state *m, const csi_report *r) {
    if (!m || !r || !r->iq) return;

    /* Establish tone map on first call */
    if (m->kept_tones == 0) {
        m->ntones = r->ntones;
        m->nss    = r->nss;
        int map[256];  /* enough for reasonable tone counts; kept_tones < ntones*nss */
        m->kept_tones = compute_kept_tones(r->ntones, r->nss, map);
        if (m->kept_tones < MOTION_MIN_TONES) {
            m->kept_tones = 0;
            return;
        }

        m->baseline = calloc((size_t)m->kept_tones, sizeof(double));
        m->buf      = calloc((size_t)m->window * m->kept_tones, sizeof(double));
        if (!m->baseline || !m->buf) {
            free(m->baseline); m->baseline = NULL;
            free(m->buf);      m->buf      = NULL;
            m->kept_tones = 0;
            return;
        }

        /* Reset ring on re-init */
        m->head  = 0;
        m->count = 0;
    }

    if (m->kept_tones == 0) return;

    /* Compute full amplitude array then extract kept tones */
    double full[MAX_TONES];
    int full_n = r->ntones * r->nss;
    if (full_n > (int)sizeof(full) / sizeof(full[0])) full_n = (int)sizeof(full) / sizeof(full[0]);

    compute_amplitudes(r, full);

    /* Build kept-tone map and accumulate baseline per kept tone */
    int map[256];
    int kept = compute_kept_tones(r->ntones, r->nss, map);
    if (kept != m->kept_tones) {
        /* Tone layout changed; this shouldn't happen if CSI reports are consistent.
           Reset to avoid corruption. */
        m->kept_tones = 0;
        return;
    }

    for (int k = 0; k < m->kept_tones; k++) {
        int idx = map[k];
        if (idx >= full_n) idx = 0;
        double amp = full[idx];
        if (amp > MOTION_AMPL_MIN) {
            m->baseline[k] += amp;
        }
    }
}

void motion_baseline_finalize(motion_state *m) {
    if (!m || m->kept_tones == 0 || !m->baseline) return;

    /* Compute mean per tone; the baseline mean is the average over kept tones.
       We store per-tone mean in baseline[]. */
    int n = m->kept_tones;
    for (int k = 0; k < n; k++) {
        m->baseline[k] /= (double)n;  /* average accumulation count = n (approx, since each add contributed once per call) */
    }

    /* Compute overall baseline mean (mean over kept tones of their mean amplitude) */
    double bl_mean = 0.0;
    for (int k = 0; k < n; k++) {
        bl_mean += m->baseline[k];
    }
    bl_mean /= (double)n;

    /* Clamp: threshold = 1 + alpha is the target detection threshold relative to
       baseline. But if baseline is noisy/moving, we must not let the effective
       threshold permanently kill detection. We floor at MOTION_LO_THRESH and
       cap at MOTION_HI_THRESH relative to baseline mean. */
    if (bl_mean < MOTION_AMPL_MIN) bl_mean = MOTION_AMPL_MIN;

    /* Store the clamped baseline mean for use in motion_update. */
    m->baseline_mean = bl_mean;
}

double motion_update(motion_state *m, const csi_report *r, int *is_motion, int *have_signal) {
    if (!m || !r || !r->iq || !is_motion || !have_signal) {
        if (is_motion) *is_motion = 0;
        if (have_signal) *have_signal = 0;
        return 0.0;
    }

    *is_motion = 0;
    *have_signal = 0;

    if (m->kept_tones == 0) {
        return 0.0;
    }

    int n = m->kept_tones;
    int W = m->window;

    /* Compute current amplitude vector for kept tones */
    double cur_amp[MAX_TONES];
    int full_n = r->ntones * r->nss;
    if (full_n > (int)sizeof(cur_amp) / sizeof(cur_amp[0])) full_n = (int)sizeof(cur_amp) / sizeof(cur_amp[0]);
    compute_amplitudes(r, cur_amp);

    /* Build kept-tone map to correctly index into the amplitude array */
    int map[256];
    int kept = compute_kept_tones(r->ntones, r->nss, map);
    if (kept != n) {
        /* Inconsistent CSI; skip this sample */
        return 0.0;
    }

    /* Push into ring buffer at head position */
    for (int k = 0; k < n; k++) {
        int full_idx = map[k];
        if (full_idx >= full_n) full_idx = 0;
        double amp = cur_amp[full_idx] > MOTION_AMPL_MIN ? cur_amp[full_idx] : 0.0;
        m->buf[m->head * n + k] = amp;
    }
    m->head = (m->head + 1) % W;
    m->count++;

    /* If fewer than W samples accumulated, report starved */
    if (m->count < W) {
        *have_signal = 0;
        return 0.0;
    }
    *have_signal = 1;

    /* Compute stddev across window for each kept tone, then mean of those stddevs */
    double sum_stddev = 0.0;
    for (int k = 0; k < n; k++) {
        /* Gather W samples for tone k from ring */
        double samples[W];
        for (int w = 0; w < W; w++) {
            int idx = (m->head + w) % W;
            samples[w] = m->buf[idx * n + k];
        }
        /* Mean */
        double mean = 0.0;
        for (int w = 0; w < W; w++) mean += samples[w];
        mean /= (double)W;
        /* Stddev */
        double var = 0.0;
        for (int w = 0; w < W; w++) {
            double d = samples[w] - mean;
            var += d * d;
        }
        var /= (double)W;
        double stddev = sqrt(var);
        sum_stddev += stddev;
    }
    double mean_stddev = sum_stddev / (double)n;

    /* Baseline mean from finalize */
    double bl_mean = m->baseline_mean;
    if (bl_mean < MOTION_AMPL_MIN) bl_mean = MOTION_AMPL_MIN;

    /* Score = mean_stddev / baseline_mean */
    double score = mean_stddev / bl_mean;

    /* Threshold: 1 + alpha, clamped to [MOTION_LO_THRESH, MOTION_HI_THRESH] */
    double thresh = 1.0 + m->alpha;
    if (thresh < MOTION_LO_THRESH) thresh = MOTION_LO_THRESH;
    if (thresh > MOTION_HI_THRESH) thresh = MOTION_HI_THRESH;

    *is_motion = (score > thresh) ? 1 : 0;

    return score;
}

void motion_free(motion_state *m) {
    if (!m) return;
    free(m->baseline);
    free(m->buf);
    memset(m, 0, sizeof(*m));
}
