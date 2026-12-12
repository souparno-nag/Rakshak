/* Demo line 1: a fictional single line from Station A to Station B, 12 km (brief section 11.1).
 * ILLUSTRATIVE data. Positions are metres from Station A; speeds m/s. */
#pragma once
#include "rk_params.h"
#include "rk_trackdb.h"

#define RK_L1_LENGTH_M 12000.0
#define RK_L1_N_SIG    6          /* S1..S6; signal id = index + 1 */
#define RK_L1_N_TAG    16         /* tag id = index */
#define RK_L1_N_SEG    5

extern const double rk_l1_sig_pos[RK_L1_N_SIG];
extern const char  *rk_l1_sig_name[RK_L1_N_SIG];
extern const double rk_l1_tag_pos[RK_L1_N_TAG];

/* Static speed profile segment: [from_m, to_m) at v_mps. */
typedef rk_db_seg_t rk_l1_seg_t;
extern const rk_l1_seg_t rk_l1_seg[RK_L1_N_SEG];

/* Static MRSP at x (m/s). Outside the line the nearest segment applies. */
double rk_l1_mrsp_at(double x);
/* Minimum static MRSP over [x_lo, x_hi]: a limit applies while any part of the train is inside it. */
double rk_l1_mrsp_over(double x_lo, double x_hi);
/* Gradient (rise over run) with the signature libcurves expects: falling 1 in 150 from 8,000 to 10,000 m. */
double rk_l1_grad(const void *ctx, double x);
/* Position of the first signal strictly ahead of x, or -1 and *idx = -1 when none. */
int    rk_l1_next_signal(double x, double *pos_out);

/* The same data as an onboard database for libatp. */
const rk_trackdb_t *rk_l1_trackdb(void);
