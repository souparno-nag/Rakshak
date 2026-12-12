#include "rk_track_line1.h"
#include <stddef.h>

const double rk_l1_sig_pos[RK_L1_N_SIG] = { 700.0, 3000.0, 6000.0, 9000.0, 11500.0, 11900.0 };
const char  *rk_l1_sig_name[RK_L1_N_SIG] = { "S1", "S2", "S3", "S4", "S5", "S6" };

const double rk_l1_tag_pos[RK_L1_N_TAG] = {
    650.0, 1000.0, 2000.0, 2950.0, 4000.0, 4150.0, 5000.0, 5950.0,
    7000.0, 7350.0, 8000.0, 8950.0, 10000.0, 11000.0, 11450.0, 11850.0
};

const rk_l1_seg_t rk_l1_seg[RK_L1_N_SEG] = {
    {     0.0,  1000.0,  60.0 * RK_KMH },
    {  1000.0,  4200.0, 110.0 * RK_KMH },
    {  4200.0,  4800.0,  75.0 * RK_KMH },
    {  4800.0, 11000.0, 110.0 * RK_KMH },
    { 11000.0, 12000.0,  60.0 * RK_KMH },
};

double rk_l1_mrsp_at(double x)
{
    for (int i = 0; i < RK_L1_N_SEG; i++) {
        if (x < rk_l1_seg[i].to_m) {
            return rk_l1_seg[i].v_mps;
        }
    }
    return rk_l1_seg[RK_L1_N_SEG - 1].v_mps;
}

double rk_l1_mrsp_over(double x_lo, double x_hi)
{
    double v = rk_l1_mrsp_at(x_hi);
    for (int i = 0; i < RK_L1_N_SEG; i++) {
        if (rk_l1_seg[i].from_m <= x_hi && rk_l1_seg[i].to_m > x_lo && rk_l1_seg[i].v_mps < v) {
            v = rk_l1_seg[i].v_mps;
        }
    }
    return v;
}

double rk_l1_grad(const void *ctx, double x)
{
    (void)ctx;
    return (x >= 8000.0 && x < 10000.0) ? -1.0 / 150.0 : 0.0;
}

int rk_l1_next_signal(double x, double *pos_out)
{
    for (int i = 0; i < RK_L1_N_SIG; i++) {
        if (rk_l1_sig_pos[i] > x) {
            if (pos_out != NULL) {
                *pos_out = rk_l1_sig_pos[i];
            }
            return i;
        }
    }
    return -1;
}

static const rk_trackdb_t l1_db = {
    RK_L1_N_TAG, rk_l1_tag_pos, RK_L1_N_SIG, rk_l1_sig_pos, RK_L1_N_SEG, rk_l1_seg, rk_l1_grad, RK_TRAIN_VMAX
};

const rk_trackdb_t *rk_l1_trackdb(void)
{
    return &l1_db;
}
