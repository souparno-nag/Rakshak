/* Tests libcurves against the golden vectors written by tools/curves_ref.py (brief section 9.12).
 * usage: test_curves [golden_dir]     (default: host/tests/golden)
 * Tolerances: positions and distances 0.5 m, v_perm 0.2 km/h, dV and V_ura 0.001 km/h.
 * V_bec is not named in 9.12; it is a speed, so it is held to the strict 0.001 km/h. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "curves.h"

#define TOL_POS   0.5
#define TOL_VPERM 0.2
#define TOL_DV    0.001
#define TOL_VBEC  0.001
#define MAX_FIELDS 24
#define MAX_REPORTED_FAILS 20

static int g_fail = 0;
static int g_checks = 0;

typedef struct { const char *name; double tol; double worst; int n; } column_t;

static void check(column_t *col, double got, double want, const char *ctx)
{
    double d = fabs(got - want);
    g_checks++;
    col->n++;
    if (!(d <= col->tol)) {   /* also catches NaN */
        if (g_fail < MAX_REPORTED_FAILS) {
            printf("FAIL %s [%s]: got %.6f want %.6f diff %.6f > %.6f\n", ctx, col->name, got, want, d, col->tol);
        }
        g_fail++;
        d = (d == d) ? d : INFINITY;
    }
    if (d > col->worst) {
        col->worst = d;
    }
}

static void print_columns(const char *title, const column_t *cols, int n)
{
    printf("%s\n", title);
    for (int i = 0; i < n; i++) {
        printf("  %-10s worst diff %.6f (tol %.3f, %d values)\n", cols[i].name, cols[i].worst, cols[i].tol, cols[i].n);
    }
}

/* Split a CSV line (no quoting) in place. Empty fields are kept. Returns the field count. */
static int split(char *line, char **f, int max)
{
    int n = 0;
    line[strcspn(line, "\r\n")] = '\0';
    char *p = line;
    for (;;) {
        if (n >= max) {
            return -1;
        }
        f[n++] = p;
        char *c = strchr(p, ',');
        if (c == NULL) {
            return n;
        }
        *c = '\0';
        p = c + 1;
    }
}

static FILE *open_golden(const char *dir, const char *name)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *fp = fopen(path, "r");
    if (fp == NULL) {
        printf("FAIL cannot open %s (run 'make golden' if the files are missing)\n", path);
        g_fail++;
    }
    return fp;
}

/* ---- gradient profiles of the golden vectors ---- */
static double grad_line1(const void *ctx, double x)
{
    (void)ctx;
    return (x >= 8000.0 && x < 10000.0) ? -1.0 / 150.0 : 0.0;
}

static rk_grad_fn grad_by_name(const char *name, int *ok)
{
    *ok = 1;
    if (strcmp(name, "flat") == 0) {
        return NULL;
    }
    if (strcmp(name, "line1") == 0) {
        return grad_line1;
    }
    *ok = 0;
    return NULL;
}

static rk_target_t g_target;   /* ~192 kB: static, not on the stack */

static void test_dv(const char *dir)
{
    static column_t cols[] = {
        {"dv_warning", TOL_DV, 0, 0}, {"dv_sbi", TOL_DV, 0, 0}, {"dv_ebi", TOL_DV, 0, 0}, {"v_ura", TOL_DV, 0, 0},
    };
    FILE *fp = open_golden(dir, "curves_golden_dv.csv");
    if (fp == NULL) {
        return;
    }
    char line[512], *f[MAX_FIELDS];
    int rows = 0;
    if (fgets(line, sizeof line, fp) == NULL) {   /* header */
        printf("FAIL dv: empty file\n");
        g_fail++;
    }
    while (fgets(line, sizeof line, fp) != NULL) {
        if (split(line, f, MAX_FIELDS) != 5) {
            printf("FAIL dv: malformed row\n");
            g_fail++;
            continue;
        }
        double v_kmh = atof(f[0]);
        double v = v_kmh * RK_KMH;
        char ctx[64];
        snprintf(ctx, sizeof ctx, "dv v=%g km/h", v_kmh);
        check(&cols[0], rk_dv_warning(v) / RK_KMH, atof(f[1]), ctx);
        check(&cols[1], rk_dv_sbi(v) / RK_KMH, atof(f[2]), ctx);
        check(&cols[2], rk_dv_ebi(v) / RK_KMH, atof(f[3]), ctx);
        check(&cols[3], rk_v_ura(v) / RK_KMH, atof(f[4]), ctx);
        rows++;
    }
    fclose(fp);
    printf("dV rows: %d\n", rows);
    print_columns("dV / V_ura (km/h)", cols, 4);
    if (rows != 7) {
        printf("FAIL dv: expected 7 rows, got %d\n", rows);
        g_fail++;
    }
}

static void test_limits(const char *dir)
{
    static column_t cols[] = {
        {"EBI", TOL_POS, 0, 0}, {"SBI1", TOL_POS, 0, 0}, {"SBI2", TOL_POS, 0, 0}, {"SBI", TOL_POS, 0, 0},
        {"W", TOL_POS, 0, 0}, {"P", TOL_POS, 0, 0}, {"I", TOL_POS, 0, 0},
        {"V_bec_kmh", TOL_VBEC, 0, 0}, {"D_bec_m", TOL_POS, 0, 0},
    };
    FILE *fp = open_golden(dir, "curves_golden.csv");
    if (fp == NULL) {
        return;
    }
    char line[1024], *f[MAX_FIELDS];
    char key[256] = "", last[256];
    int rows = 0;
    if (fgets(line, sizeof line, fp) == NULL) {   /* header */
        printf("FAIL empty golden file\n");
        g_fail++;
    }
    while (fgets(line, sizeof line, fp) != NULL) {
        if (split(line, f, MAX_FIELDS) != 17) {
            printf("FAIL limits: malformed row\n");
            g_fail++;
            continue;
        }
        /* case,kind,target_pos,v_target_kmh,grad,k_safe,a_est,v_est_kmh,EBI,SBI1,SBI2,SBI,W,P,I,V_bec_kmh,D_bec_m */
        rk_target_kind_t kind = strcmp(f[1], "EOA") == 0 ? RK_TARGET_EOA : RK_TARGET_SPEED;
        double pos = atof(f[2]), vt = atof(f[3]) * RK_KMH, k = atof(f[5]);
        snprintf(last, sizeof last, "%s|%s|%s|%s|%s", f[0], f[1], f[2], f[4], f[5]);
        if (strcmp(last, key) != 0) {   /* build the curves once per target and K */
            int ok;
            rk_grad_fn g = grad_by_name(f[4], &ok);
            if (!ok || rk_target_build(&g_target, kind, pos, vt, k, g, NULL) != 0) {
                printf("FAIL limits: cannot build target %s\n", last);
                g_fail++;
                key[0] = '\0';
                continue;
            }
            strcpy(key, last);
        }
        double a_est = atof(f[6]), v_est = atof(f[7]) * RK_KMH;
        char ctx[128];
        snprintf(ctx, sizeof ctx, "%s K=%s a=%s v=%s", f[0], f[5], f[6], f[7]);
        rk_limits_t lim;
        if (rk_limits(&g_target, v_est, a_est, &lim) != 1) {
            printf("FAIL %s: limits not relevant or invalid\n", ctx);
            g_fail++;
            continue;
        }
        check(&cols[0], lim.ebi, atof(f[8]), ctx);
        if (kind == RK_TARGET_EOA) {
            check(&cols[1], lim.sbi1, atof(f[9]), ctx);
        } else if (f[9][0] != '\0' || lim.has_sbi1) {
            printf("FAIL %s: SBI1 must be absent for SPEED targets\n", ctx);
            g_fail++;
        }
        check(&cols[2], lim.sbi2, atof(f[10]), ctx);
        check(&cols[3], lim.sbi, atof(f[11]), ctx);
        check(&cols[4], lim.w, atof(f[12]), ctx);
        check(&cols[5], lim.p, atof(f[13]), ctx);
        check(&cols[6], lim.i, atof(f[14]), ctx);
        check(&cols[7], lim.v_bec / RK_KMH, atof(f[15]), ctx);
        check(&cols[8], lim.d_bec, atof(f[16]), ctx);
        rows++;
    }
    fclose(fp);
    printf("limit rows: %d\n", rows);
    print_columns("Limits (m; V_bec km/h)", cols, 9);
    if (rows != 124) {
        printf("FAIL limits: expected 124 rows, got %d\n", rows);
        g_fail++;
    }
}

static void test_vperm(const char *dir)
{
    static column_t cols[] = {{"v_perm_kmh", TOL_VPERM, 0, 0}};
    FILE *fp = open_golden(dir, "curves_golden_vperm.csv");
    if (fp == NULL) {
        return;
    }
    char line[512], *f[MAX_FIELDS];
    int rows = 0;
    if (fgets(line, sizeof line, fp) == NULL) {   /* header */
        printf("FAIL empty golden file\n");
        g_fail++;
    }
    while (fgets(line, sizeof line, fp) != NULL) {
        if (split(line, f, MAX_FIELDS) != 4) {
            printf("FAIL vperm: malformed row\n");
            g_fail++;
            continue;
        }
        /* The vperm file names its case only; parameters per brief 9.12 / the reference's write_golden. */
        int ok;
        if (strcmp(f[0], "EOA_S2_flat") == 0) {
            ok = rk_target_build(&g_target, RK_TARGET_EOA, 3000.0, 0.0, RK_K_SAFE, NULL, NULL) == 0;
        } else if (strcmp(f[0], "SPEED75_curve") == 0) {
            ok = rk_target_build(&g_target, RK_TARGET_SPEED, 4200.0, 75.0 * RK_KMH, RK_K_SAFE, NULL, NULL) == 0;
        } else {
            ok = 0;
        }
        if (!ok) {
            printf("FAIL vperm: unknown case %s\n", f[0]);
            g_fail++;
            continue;
        }
        double pos_est = atof(f[1]), v_mrsp = atof(f[2]) * RK_KMH;
        char ctx[96];
        snprintf(ctx, sizeof ctx, "vperm %s pos_est=%s", f[0], f[1]);
        check(&cols[0], rk_permitted_speed(&g_target, pos_est, v_mrsp, 0.0) / RK_KMH, atof(f[3]), ctx);
        rows++;
    }
    fclose(fp);
    printf("v_perm rows: %d\n", rows);
    print_columns("Permitted speed (km/h)", cols, 1);
    if (rows != 16) {
        printf("FAIL vperm: expected 16 rows, got %d\n", rows);
        g_fail++;
    }
}

/* Extra checks beyond the golden files: curve edge cases and the guaranteed EB distances of brief 9.11. */
static void expect(int cond, const char *what)
{
    g_checks++;
    if (!cond) {
        printf("FAIL %s\n", what);
        g_fail++;
    }
}

static rk_curve_t g_curve;

static void test_extras(void)
{
    expect(rk_curve_build(&g_curve, 0.0, 0.0, RK_DECEL_EB, RK_K_SAFE, NULL, NULL) == 0, "build flat EB curve");
    expect(rk_pos_for_speed(&g_curve, 0.0) == 0.0, "pos_for_speed(0) is the target");
    expect(rk_pos_for_speed(&g_curve, 1e9) == -6000.0, "pos_for_speed above curve gives the far end (-SPAN)");
    expect(rk_pos_for_speed(&g_curve, NAN) == -6000.0, "pos_for_speed(NaN) fails to the far end");
    expect(g_curve.v[RK_CURVE_N - 1] > g_curve.v[RK_CURVE_N - 2], "curve speeds strictly increase");
    /* Guaranteed EB distance on the flat (brief 9.11): 605.5 m from 110, 304.0 from 80, 72.5 from 40 km/h. */
    static const double kmh[] = {110.0, 80.0, 40.0}, want[] = {605.5, 304.0, 72.5};
    for (int i = 0; i < 3; i++) {
        double d = -rk_pos_for_speed(&g_curve, kmh[i] * RK_KMH);
        char msg[96];
        snprintf(msg, sizeof msg, "guaranteed EB distance from %g km/h: %.2f (want %.1f)", kmh[i], d, want[i]);
        expect(fabs(d - want[i]) <= 0.1, msg);
    }
    /* Invalid arguments are rejected. */
    expect(rk_curve_build(NULL, 0.0, 0.0, RK_DECEL_EB, RK_K_SAFE, NULL, NULL) == -1, "NULL curve rejected");
    expect(rk_curve_build(&g_curve, 0.0, 0.0, RK_DECEL_EB, 0.0, NULL, NULL) == -1, "K = 0 rejected");
    expect(rk_curve_build(&g_curve, 0.0, 0.0, RK_DECEL_EB, 1.5, NULL, NULL) == -1, "K > 1 rejected");
    expect(rk_curve_build(&g_curve, 0.0, -1.0, RK_DECEL_SB, 0.0, NULL, NULL) == -1, "negative v_target rejected");
    expect(rk_permitted_speed(NULL, 0.0, 30.0, 0.0) == 0.0, "permitted speed fails safe (0) on NULL");
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "-h") == 0) {
        printf("usage: test_curves [golden_dir]\nChecks libcurves against the golden CSVs (default host/tests/golden).\n");
        return 0;
    }
    const char *dir = argc > 1 ? argv[1] : "host/tests/golden";
    test_dv(dir);
    test_limits(dir);
    test_vperm(dir);
    test_extras();
    printf("%d checks, %d failures\n", g_checks, g_fail);
    printf(g_fail == 0 ? "PASS\n" : "FAIL\n");
    return g_fail == 0 ? 0 : 1;
}
