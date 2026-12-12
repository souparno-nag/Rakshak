/* Onboard track database as libatp sees it (brief sections 9.5, 9.6, 11.1). Portable: pointers to constant data.
 * Signal id = index + 1. The last signal is the end of the line and is always treated as RED. */
#pragma once
#include <stddef.h>

#define RK_DB_MAX_SEG 8

typedef struct { double from_m, to_m, v_mps; } rk_db_seg_t;   /* static speed segment [from, to) */
typedef double (*rk_db_grad_fn)(const void *ctx, double x);  /* same signature as libcurves' rk_grad_fn */

typedef struct {
    int                 n_tag;
    const double       *tag_pos;     /* ascending; tag id = index */
    int                 n_sig;
    const double       *sig_pos;     /* ascending */
    int                 n_seg;       /* at most RK_DB_MAX_SEG, ascending, contiguous from 0 */
    const rk_db_seg_t  *seg;
    rk_db_grad_fn       grad;        /* NULL = flat */
    double              v_max_mps;   /* train maximum */
} rk_trackdb_t;
