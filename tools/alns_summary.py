"""Reconcile the declared matrix before computing same-scope comparisons."""
import argparse
import datetime
import gzip
import json
import math
import statistics
from collections import Counter, defaultdict
from pathlib import Path

HISTORICAL = Path(__file__).resolve().parents[1] / "docs/p2/quality.manifest.jsonl.gz"
FIELDS = ("instance", "goal", "budget", "timeout_ms", "algorithm")
P1 = "p1-portfolio"
ALNS = "p2-alns"


def key(r):
    return (*[r[k] for k in FIELDS], r.get("adaptive"), r.get("search_seed", 0), r.get("exclude", ""))


def profile(r):
    if r["algorithm"] != ALNS:
        return r["algorithm"]
    return "no-"+r["exclude"] if r.get("exclude") else "adaptive" if r["adaptive"] else "fixed"


def unknown(r):
    return (r.get("termination") == "timeout" and r.get("timeout_ms", 0) > 0
            and r.get("status") == "invalid" and r.get("verified") == 0)


def scope(r):
    if r is None:
        return "missing"
    if r.get("process_error"):
        return "watchdog" if r["process_error"] == "watchdog" else "process_error"
    if unknown(r):
        return "no_verified"
    if r.get("status") == "partial":
        return "partial"
    return "full" if r.get("status") == "feasible" else r.get("status", "error")


def transition(a, b):
    left, right = scope(a), scope(b)
    if left == right == "partial" and set(a["pending_ids"]) != set(b["pending_ids"]):
        return "partial_changed"
    return left+"->"+right


def makespan(r):
    end = datetime.datetime.fromisoformat(r["finish"].replace("Z", "+00:00"))
    return (end.replace(tzinfo=None)-datetime.datetime(2026, 11, 2, 8)).total_seconds()/60


def validate(plan, row):
    if row.get("process_error") or row.get("exit_code", 0):
        raise ValueError(row.get("process_error") or "nonzero exit")
    for field, value in plan.items():
        if row.get(field) != value:
            raise ValueError("mismatch "+field)
    if (not isinstance(row.get("elapsed_ms"), (float, int)) or row["elapsed_ms"] < 0
            or not isinstance(row.get("peak_rss_bytes"), int) or not row.get("termination")):
        raise ValueError("missing telemetry")
    if not row["build_id"] or not row["input_digest"] or not row["roundtrip_ok"]:
        raise ValueError("build/input/archive")
    if not 0 <= row["valid"] == row["verified"] <= row["candidates"] <= row["budget"]:
        raise ValueError("invalid candidate or budget")
    if unknown(row):
        return
    if not isinstance(row.get("pending_ids"), list):
        raise ValueError("missing pending scope")
    if not row["solve_ok"] or row["violations"] or not row["verified"]:
        raise ValueError("validation")
    if not row.get("expectation_ok", True):
        raise ValueError("fixture expectation")
    ids = row["pending_ids"]
    if (scope(row) not in ("full", "partial") or row["pending"] != len(set(ids))
            or bool(ids) != (scope(row) == "partial")):
        raise ValueError("scope")
    if scope(row) == "full" and not row.get("finish"):
        raise ValueError("missing finish")
    if "family" in plan and scope(row) == "full":
        span = makespan(row)
        if (row["finish"] != row["activity_finish"] or not span.is_integer() or span <= 0
                or (plan["reference"] == "opt" and span < plan["target"])
                or span != row["makespan"] or not math.isclose(row["gap"], span/plan["target"]-1)):
            raise ValueError("reference or makespan")


def read(path, errors):
    with gzip.open(path, "rt", encoding="utf8") as source:
        for i, line in enumerate(source, 1):
            try:
                row = json.loads(line)
                token = key(row)
                hash(token)
                yield token, row
            except (KeyError, TypeError, ValueError) as exc:
                errors.append(f"{path} line {i}: {exc}")


def audit(path, manifest):
    errors = []
    expected = {}
    for k, plan in read(manifest, errors):
        if k in expected:
            errors.append(f"duplicate manifest key {k}")
        expected[k] = plan
    if not expected:
        errors.append("empty manifest")
    seen, valid, builds, inputs = {}, {}, set(), {}
    for k, row in read(path, errors):
        if k in seen or k not in expected:
            errors.append(("duplicate " if k in seen else "unexpected ")+str(k))
            continue
        seen[k] = row
        try:
            validate(expected[k], row)
            builds.add(row["build_id"])
            if inputs.setdefault(k[:4], row["input_digest"]) != row["input_digest"]:
                raise ValueError("mixed inputs")
            valid[k] = row
        except (TypeError, ValueError, KeyError) as exc:
            errors.append(f"{k}: {exc}")
    if len(builds) > 1:
        errors.append("mixed builds")
    for k in expected.keys()-seen.keys():
        errors.append(f"missing {k}")
    return expected, seen, valid, errors


def report(expected, seen, valid, compare=True):
    groups = defaultdict(list)
    transitions = defaultdict(Counter)
    pairs = defaultdict(list)
    for k, plan in expected.items():
        label = profile(plan)
        group = (plan["goal"], plan["budget"], plan["timeout_ms"], label)
        groups[group].append(k)
        if not compare or k[4] != ALNS:
            continue
        base = (*k[:4], P1, None, 0, "")
        comparisons = [("P1", base)]
        if label == "adaptive":
            comparisons.append(("fixed", (*k[:5], False, k[6], "")))
        for name, other in comparisons:
            if other not in expected:
                continue
            a, b = valid.get(other), valid.get(k)
            state = transition(a, b)
            tag = (*group, "vs", name)
            transitions[tag][state] += 1
            if state in ("full->full", "partial->partial"):
                field = "finish" if state == "full->full" else "subset_finish"
                if a.get(field) and b.get(field):
                    pairs[tag, state].append((a[field], b[field]))
    for group, keys in groups.items():
        rows = [valid[k] for k in keys if k in valid]
        counts = Counter(scope(seen.get(k)) for k in keys)
        complete = sum(scope(r) == "full" for r in rows)
        print("validated full / planned", complete, "/", len(keys))
        times = sorted(r["elapsed_ms"] for r in rows)
        print(group, "expected", len(keys), dict(counts), "failed/missing", len(keys)-len(rows),
              "solver_timeout", sum(r["termination"] == "timeout" for r in rows),
              "validated", sum(not unknown(r) for r in rows),
              "p50/p95 ms", (round(statistics.median(times), 2), round(times[math.ceil(.95*len(times))-1], 2))
              if times else None, "max RSS MiB", round(max((r["peak_rss_bytes"] for r in rows), default=0)/2**20, 2))
    for tag, counts in transitions.items():
        print(tag, dict(counts))
        for state in ("full->full", "partial->partial"):
            spans = pairs[tag, state]
            if spans:
                print(state, "finish earlier/equal/later", sum(b < a for a, b in spans),
                      sum(b == a for a, b in spans), sum(b > a for a, b in spans))


def quality(valid):
    matched = []
    for k, r in valid.items():
        if "family" not in r or profile(r) != "adaptive":
            continue
        triple = (valid.get((*k[:4], P1, None, 0, "")), valid.get((*k[:5], False, k[6], "")), r)
        if all(scope(x) == "full" for x in triple):
            matched.append(triple)
    if not matched:
        return
    for family in [30, 60, 90, 120, None]:
        subset = [t for t in matched if not family or t[0]["family"] == family]
        print(family or "all", len(subset), "median gap %, mean gap %")
        for label, rows in zip(("P1", "fixed", "adaptive"), zip(*subset)):
            gaps = [r["gap"]*100 for r in rows]
            print(label, round(statistics.median(gaps), 3), round(statistics.mean(gaps), 3))
        for i, j in [(1, 0), (2, 0), (2, 1)]:
            changes = [r[i]["makespan"]-r[j]["makespan"] for r in subset]
            print(i, "vs", j, "wins/ties/losses", sum(c < 0 for c in changes),
                  changes.count(0), sum(c > 0 for c in changes))


def summarize(path, manifest):
    expected, seen, valid, errors = audit(path, manifest)
    report(expected, seen, valid, compare=not errors)
    if errors:
        raise ValueError("\n".join(errors))
    quality(valid)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("path", nargs="?", default="docs/p2/quality.jsonl.gz")
    parser.add_argument("--manifest", default=HISTORICAL)
    args = parser.parse_args()
    summarize(args.path, args.manifest)
