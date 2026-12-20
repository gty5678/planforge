"""Summarize matched PSPLIB comparisons, retaining zero gaps and all seeds."""
import gzip
import json
import math
import statistics
import sys
from collections import defaultdict

from paired_gate import require


def metrics(rows):
    times = sorted(r["elapsed_ms"] for r in rows)
    return (round(statistics.median(r["gap"] for r in rows)*100, 3),
            round(statistics.mean(r["gap"] for r in rows)*100, 3),
            round(statistics.median(times), 2), round(times[math.ceil(.95*len(times))-1], 2),
            round(max(r["peak_rss_bytes"] for r in rows)/2**20, 2))


def summarize(path):
    groups = defaultdict(dict)
    with gzip.open(path, "rt", encoding="utf8") as source:
        for row in map(json.loads, source):
            require(row["solve_ok"] and row["roundtrip_ok"] and not row["violations"], "invalid")
            require(row["status"] == "feasible" and row["verified"] == row["valid"] > 0, "not complete")
            key = row["family"], row["instance"]
            profile = row["algorithm"] if row.get("adaptive", True) else "fixed"
            token = (profile, row.get("search_seed", 0))
            require(token not in groups[key], "duplicate")
            groups[key][token] = row

    for family in [30, 60, 90, 120, None]:
        matched = []
        for (n, name), group in groups.items():
            if family and family != n:
                continue
            require(len(group) == 11, name)
            for field in ("input_digest", "target", "budget", "build_id", "reference", "timeout_ms"):
                require(len({r[field] for r in group.values()}) == 1, name)
            for seed in range(1, 6):
                matched.append((group["p1-portfolio", 0], group["fixed", seed], group["p2-alns", seed]))
        print(family or "all", len(matched), "median gap %, mean gap %, p50/p95 ms, max RSS MiB")
        for label, rows in zip(("P1", "fixed", "adaptive"), zip(*matched)):
            print(label, *metrics(rows))
        for i, j in [(1, 0), (2, 0), (2, 1)]:
            changes = [r[i]["makespan"]-r[j]["makespan"] for r in matched]
            print(i, "vs", j, "wins/ties/losses", sum(c < 0 for c in changes),
                  changes.count(0), sum(c > 0 for c in changes))


if __name__ == "__main__":
    summarize(sys.argv[1] if len(sys.argv) > 1 else "docs/p2/quality.jsonl.gz")
