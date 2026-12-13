#!/usr/bin/env python3
"""Train the adhesion advisor of Rakshak (brief 4.2 N2, 19 N2 extra) and write qnx/advisord/coeffs.h.

The advisor is a logistic regression on SYNTHETIC data: no real railway or measurement data is used. The generator below says how the
synthetic world works, in a few lines, and the model is trained on samples of it. It is a small learned model and nothing more (brief 6, rule 10).

Features, as advisord computes them from /rakshak_world once a second (qnx/advisord/advisor.h):
    x0  rain          0 or 1, the scenario's flag
    x1  slides_per_km wheel-slide events per km over the last 2 km travelled (capped at 10)
    x2  demand        mean braking demand over the last 60 s as a fraction of the dry adhesion limit (0..1)
Label: low adhesion (the rail gives less than 90% of the dry grip). advisord publishes k = 0.9 - 0.2 p with p = sigmoid(w.x + b).

The generator (all numbers illustrative), written to follow the plant of simd (a slide happens when the braking demand is above the
adhesion factor, as a fraction of the dry limit):
    low adhesion with probability 0.4: the adhesion factor f is uniform in 0.55..0.85; otherwise uniform in 0.92..1.0;
    rain with probability 0.9 when adhesion is low and 0.1 when it is not;
    the train has braked recently with probability 0.6 (demand d uniform in 0.2..1), else d is 0;
    wheel-slide events per km are Poisson with mean 10 * max(d - f, 0).

The model is constrained to non-negative weights: more rain, more slides or more braking can never make the advisor more relaxed. (Without
the constraint the demand weight comes out negative, because in this world a train that brakes hard without sliding is probably on dry rail;
but a K that rises as soon as the train starts to brake is not a behaviour we want from an advisor.) A feature whose weight would be
negative is dropped and the model refitted.

Pure Python (no numpy, no scikit-learn): the random numbers come from random.Random(SEED) (Mersenne Twister, the same on every
machine) and the fit is Newton's method on the log-likelihood (IRLS), so the same seed gives the same coefficients everywhere.
Only the generator is committed, never the data.

usage: train_advisor.py [-o qnx/advisord/coeffs.h]     train, print the held-out accuracy and write the header
       train_advisor.py --check [-o ...]               train again and fail unless the file on disk is what this script writes
"""
import argparse
import math
import os
import random
import sys

SEED = 2026
N = 12000
TEST_FRACTION = 0.25
SLIDE_CAP = 10.0
NF = 3
MIN_ACCURACY = 0.85
REF_X = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 3.0, 0.5), (1.0, 2.0, 0.8)]


def poisson(rng, lam):
    """Knuth's method: fine for the small means used here."""
    if lam <= 0.0:
        return 0
    limit = math.exp(-lam)
    k, p = 0, 1.0
    while True:
        p *= rng.random()
        if p <= limit:
            return k
        k += 1


def generate(n, seed):
    rng = random.Random(seed)
    rows = []
    for _ in range(n):
        low = 1 if rng.random() < 0.4 else 0
        f = rng.uniform(0.55, 0.85) if low else rng.uniform(0.92, 1.0)
        rain = 1.0 if rng.random() < (0.9 if low else 0.1) else 0.0
        demand = rng.uniform(0.2, 1.0) if rng.random() < 0.6 else 0.0
        slides = min(float(poisson(rng, 10.0 * max(demand - f, 0.0))), SLIDE_CAP)
        rows.append(((rain, slides, demand), low))
    return rows


def sigmoid(z):
    if z >= 0:
        return 1.0 / (1.0 + math.exp(-z))
    e = math.exp(z)
    return e / (1.0 + e)


def solve(a, b):
    """Gaussian elimination with partial pivoting for the small normal equations."""
    n = len(b)
    m = [row[:] + [b[i]] for i, row in enumerate(a)]
    for c in range(n):
        piv = max(range(c, n), key=lambda r: abs(m[r][c]))
        m[c], m[piv] = m[piv], m[c]
        for r in range(c + 1, n):
            f = m[r][c] / m[c][c]
            for k in range(c, n + 1):
                m[r][k] -= f * m[c][k]
    x = [0.0] * n
    for r in range(n - 1, -1, -1):
        x[r] = (m[r][n] - sum(m[r][k] * x[k] for k in range(r + 1, n))) / m[r][r]
    return x


def fit(rows, ridge=1e-4, iters=25, active=None):
    """Logistic regression by Newton's method; theta = [w0, w1, w2, b]; a small ridge keeps the Hessian well conditioned.
    Features not in `active` are held at weight 0."""
    d = NF + 1
    active = list(range(NF)) if active is None else active
    theta = [0.0] * d
    for _ in range(iters):
        grad = [0.0] * d
        hess = [[0.0] * d for _ in range(d)]
        for x, y in rows:
            xv = [v if i in active or i == NF else 0.0 for i, v in enumerate(list(x) + [1.0])]
            p = sigmoid(sum(t * v for t, v in zip(theta, xv)))
            w = p * (1.0 - p)
            for i in range(d):
                grad[i] += (p - y) * xv[i]
                for j in range(d):
                    hess[i][j] += w * xv[i] * xv[j]
        for i in range(NF):
            grad[i] += ridge * theta[i]
            hess[i][i] += ridge if i in active else 1.0   # a dropped feature: its row is pinned so that its step is 0
        for i in range(NF):
            if i not in active:
                grad[i] = 0.0
        step = solve(hess, grad)
        theta = [t - s for t, s in zip(theta, step)]
        if max(abs(s) for s in step) < 1e-12:
            break
    return theta


def fit_nonneg(rows):
    """Drop, one at a time, the feature with the most negative weight and refit, until every weight is >= 0."""
    active = list(range(NF))
    while True:
        theta = fit(rows, active=active)
        neg = [i for i in active if theta[i] < 0.0]
        if not neg:
            return theta
        active.remove(min(neg, key=lambda i: theta[i]))


def accuracy(theta, rows):
    ok = 0
    for x, y in rows:
        p = sigmoid(sum(t * v for t, v in zip(theta, list(x) + [1.0])))
        ok += (p >= 0.5) == (y == 1)
    return ok / len(rows)


def render(theta, acc_train, acc_test, n_train, n_test, free):
    w, b = theta[:NF], theta[NF]
    ref = [sigmoid(sum(wi * xi for wi, xi in zip(w, x)) + b) for x in REF_X]
    f = lambda v: "%.12g" % v
    out = []
    out.append("/* GENERATED by tools/train_advisor.py (seed %d). Do not edit: run the script again. */" % SEED)
    out.append("/* Logistic regression on synthetic data (no real data): %d training and %d held-out samples; accuracy %.4f on the training set and %.4f held out." % (n_train, n_test, acc_train, acc_test))
    out.append(" * p = sigmoid(w . x + b), x = { rain, wheel-slide events per km (last 2 km, capped at %g), recent brake demand (0..1) }." % SLIDE_CAP)
    dropped = [n for n, v in zip(("rain", "slides per km", "brake demand"), w) if v == 0.0]
    out.append(" * Weights are constrained to be >= 0 (more evidence of a slippery rail never relaxes K). Unconstrained fit: w = { %s }, b = %s;%s */"
               % (", ".join("%.4f" % v for v in free[:NF]), "%.4f" % free[NF],
                  (" dropped by the constraint: %s." % ", ".join(dropped)) if dropped else " nothing was dropped."))
    out.append("#pragma once")
    out.append("#define RK_ADV_NF 3")
    out.append("#define RK_ADV_SLIDE_CAP %s" % f(SLIDE_CAP))
    out.append("static const double RK_ADV_W[RK_ADV_NF] = { %s };" % ", ".join(f(v) for v in w))
    out.append("static const double RK_ADV_B = %s;" % f(b))
    out.append("/* reference vectors: the trainer's own p, to check that the C code evaluates the same model (host/tests/test_advisor.c) */")
    out.append("#define RK_ADV_REF_N %d" % len(REF_X))
    out.append("static const double RK_ADV_REF_X[RK_ADV_REF_N][RK_ADV_NF] = { %s };" % ", ".join("{ %s }" % ", ".join(f(v) for v in x) for x in REF_X))
    out.append("static const double RK_ADV_REF_P[RK_ADV_REF_N] = { %s };" % ", ".join("%.15g" % p for p in ref))
    return "\n".join(out) + "\n"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-o", "--output", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "qnx", "advisord", "coeffs.h"))
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    rows = generate(N, SEED)
    n_test = int(N * TEST_FRACTION)
    train, test = rows[n_test:], rows[:n_test]
    theta = fit_nonneg(train)
    free = fit(train)
    acc_train, acc_test = accuracy(theta, train), accuracy(theta, test)
    base = max(sum(y for _, y in test), len(test) - sum(y for _, y in test)) / len(test)
    print("samples: %d training, %d held out (seed %d); low-adhesion share %.3f" % (len(train), len(test), SEED, sum(y for _, y in rows) / len(rows)))
    print("weights: rain %.4f, slides per km %.4f, demand %.4f; bias %.4f" % (theta[0], theta[1], theta[2], theta[3]))
    print("accuracy: %.4f training, %.4f held out (always guessing the common class: %.4f)" % (acc_train, acc_test, base))
    for x, label in ((REF_X[0], "dry, no braking"), (REF_X[1], "rain, no braking")):
        p = sigmoid(sum(w * v for w, v in zip(theta[:NF], x)) + theta[NF])
        print("p(%s) = %.3f, so K = %.3f" % (label, p, 0.9 - 0.2 * p))
    print("unconstrained fit: rain %.4f, slides per km %.4f, demand %.4f; bias %.4f (held-out accuracy %.4f)" % (free[0], free[1], free[2], free[3], accuracy(free, test)))
    text = render(theta, acc_train, acc_test, len(train), len(test), free)
    if acc_test < MIN_ACCURACY:
        print("held-out accuracy %.4f is below %.2f" % (acc_test, MIN_ACCURACY), file=sys.stderr)
        return 1
    if a.check:
        try:
            have = open(a.output).read()
        except OSError:
            have = None
        if have != text:
            print("%s is not what this script writes: run tools/train_advisor.py" % a.output, file=sys.stderr)
            return 1
        print("%s matches" % a.output)
        return 0
    with open(a.output, "w") as f:
        f.write(text)
    print("wrote %s" % a.output)
    return 0


if __name__ == "__main__":
    sys.exit(main())
