#!/usr/bin/env python3
"""Aggregate p1-matching-trial outputs: python3 -I aggregate.py <dir> [variants...]"""
import csv, sys, statistics, os

d = sys.argv[1]
variants = sys.argv[2:] or ["baseline", "A", "B"]


def q(values, f):
    v = sorted(values)
    if not v:
        return float("nan")
    import math
    return v[min(len(v) - 1, max(0, math.ceil(f * len(v)) - 1))]


print("variant,profile,runs,fixes,matched,unmatched,wrong,wrong_pct,jumps,longest_wrong_s,"
      "cross_p95,err_p50,err_p95,false_reroutes,runs_with_false_reroute,match_ms_p50_med")
for v in variants:
    runs = list(csv.DictReader(open(os.path.join(d, f"runs-{v}.csv"))))
    fixes = list(csv.DictReader(open(os.path.join(d, f"fixes-{v}.csv"))))
    for profile in sorted({r["profile"] for r in runs}) + ["all"]:
        rs = [r for r in runs if profile == "all" or r["profile"] == profile]
        keys = {(r["area"], r["profile"], r["seed"]) for r in rs}
        fx = [f for f in fixes if (f["area"], f["profile"], f["seed"]) in keys]
        n = sum(int(r["fixes"]) for r in rs)
        m = sum(int(r["matched"]) for r in rs)
        w = sum(int(r["wrong"]) for r in rs)
        cross = [float(f["cross_m"]) for f in fx]
        err = [float(f["err_m"]) for f in fx]
        print(",".join(str(x) for x in [
            v, profile, len(rs), n, m, n - m, w, f"{100.0 * w / m:.2f}" if m else "nan",
            sum(int(r["jumps"]) for r in rs), max(int(r["longest_wrong_s"]) for r in rs),
            f"{q(cross, .95):.2f}", f"{q(err, .5):.2f}", f"{q(err, .95):.2f}",
            sum(int(r["false_reroutes"]) for r in rs), sum(int(r["false_reroutes"]) > 0 for r in rs),
            f"{statistics.median(float(r['match_ms_p50']) for r in rs):.1f}"]))
