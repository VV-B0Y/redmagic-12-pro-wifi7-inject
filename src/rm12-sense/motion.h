#ifndef MOTION_H
#define MOTION_H

#include "sense.h"

typedef struct motion_state motion_state;

void   motion_init(motion_state *m, int window, double alpha);
void   motion_baseline_add(motion_state *m, const csi_report *r);
void   motion_baseline_finalize(motion_state *m);
double motion_update(motion_state *m, const csi_report *r, int *is_motion, int *have_signal);
void   motion_free(motion_state *m);

#endif /* MOTION_H */
