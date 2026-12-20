"""Offline ALNS comparison. Run from the repository root with PSPLIB SM archives."""
import argparse
import gzip
import hashlib
import json
import re
import subprocess
import zipfile
from pathlib import Path

from paired_sm import convert, require
from alns_summary import ALNS, P1, makespan, summarize


def digest(data):
    return hashlib.sha256(data).hexdigest()


def cases(folder, samples):
    for n in (30, 60, 90, 120):
        archive = folder / f"j{n}.zip"
        kind = "opt" if n == 30 else "hrs"
        refs = archive.with_suffix("." + kind).read_bytes()
        answers = {(int(a), int(b)): int(c) for a, b, c in
                   re.findall(rb"^[ \t]*(\d+)\s+(\d+)\s+(\d+)\s", refs, re.M)}
        with zipfile.ZipFile(archive) as z:
            files = sorted(k for k in z.namelist() if k.lower().endswith(".sm"))
            expected = 600 if n == 120 else 480
            require(len(files) == len(answers) == expected and 0 < samples <= expected,
                    "incomplete PSPLIB archive or invalid sample count")
            for i in range(samples):
                name = files[i * len(files)//samples]
                a, b = map(int, re.search(fr"j{n}(\d+)_(\d+)", name, re.I).groups())
                raw = z.read(name)
                yield name, ["--stdin", "--earliest"], convert(raw.decode("latin1"), n), dict(
                    family=n, reference=kind, target=answers[a, b], source_sha256=digest(raw),
                    archive_sha256=digest(archive.read_bytes()), reference_sha256=digest(refs))
    for goal in ("stable", "continuity", "earliest"):
        yield "mixed_modes", ["--scenario", "mixed_modes", "--size", "12"] + (
            [] if goal == "stable" else ["--"+goal]), None, {}
    for name in ("floors", "event_stock_space", "pending"):
        yield name, ["--scenario", name, "--size", "15", "--earliest"], None, {}
    for path in sorted(Path("examples/levels").glob("L[345]*.pfl")):
        yield path.as_posix(), ["--stdin"], path.read_bytes(), {}


def matrix(args):
    for name, flags, data, meta in cases(args.folder, args.samples):
        if args.quality and not meta:
            continue
        if args.wall and not meta and name != "mixed_modes":
            continue
        goal = "earliest" if "--earliest" in flags else "continuity" if "--continuity" in flags else "stable"
        if name.startswith("examples/"):
            goal = re.search(rb"^objective=(\w+)", data, re.M)[1].decode()
            meta = dict(source_sha256=digest(data))
        budgets = [(32, 0), (128, 0), (512, 0), (100000, args.ms)]
        if args.wall:
            budgets = [(100000, 1000), (100000, 5000)]
        elif args.quality or name.startswith("examples/") or name in ("pending", "event_stock_space"):
            budgets = [(128, 0)]
        for budget, ms in budgets:
            profiles = [["--portfolio"], ["--alns", "--fixed"], ["--alns"]]
            if args.wall:
                profiles.append(["--alns", "--exclude", "capacity" if meta else "mode"])
            elif not args.quality:
                profiles.insert(0, [])
                if budget == 128 and ("family" in meta or name == "mixed_modes"):
                    ops = ["random", "chain", "capacity"] + ([] if meta else ["mode", "crew"])
                    profiles.extend(["--alns", "--exclude", op] for op in ops)
            for profile in profiles:
                for seed in (range(1, 6) if "--alns" in profile else [0]):
                    algorithm = ALNS if seed else P1 if profile else "p0-sweep-heap-v2"
                    plan = dict(meta, instance=name, goal=goal, budget=budget, timeout_ms=ms,
                                algorithm=algorithm)
                    if seed:
                        plan.update(search_seed=seed, adaptive="--fixed" not in profile,
                                    exclude=profile[-1] if "--exclude" in profile else "")
                    cmd = [args.exe, *flags, *profile, "--search-seed", str(seed),
                           "--candidates", str(budget), "--timeout-ms", str(ms)]
                    if seed and args.wall:
                        plan["stagnation_limit"] = args.stagnation
                        cmd.extend(["--stagnation", str(args.stagnation)])
                    yield plan, cmd, data


def execute(plan, cmd, data, watchdog):
    try:
        child = subprocess.run(cmd, input=data, capture_output=True, timeout=watchdog)
    except subprocess.TimeoutExpired as exc:
        return dict(plan, process_error="watchdog", stdout=(exc.stdout or b"").decode(errors="replace"))
    except OSError as exc:
        return dict(plan, process_error=str(exc))
    try:
        row = json.loads(child.stdout)
        if not isinstance(row, dict):
            raise ValueError("expected object")
    except ValueError:
        return dict(plan, process_error="invalid JSON", exit_code=child.returncode,
                    stdout=child.stdout.decode(errors="replace"), stderr=child.stderr.decode(errors="replace"))
    row["exit_code"] = child.returncode
    if child.returncode:
        row.update(process_error="nonzero exit", stderr=child.stderr.decode(errors="replace"))
    for field in ("goal", "timeout_ms", "budget", "algorithm", "search_seed", "adaptive", "exclude"):
        if plan.get(field) != row.get(field):
            row.update(process_error="configuration mismatch", observed=dict(row))
            break
    if "stagnation_limit" in plan and row.get("stagnation_limit") != plan["stagnation_limit"]:
        row.update(process_error="stagnation mismatch", observed=dict(row))
    row.update(plan)
    if "family" in plan and row.get("status") == "feasible":
        try:
            span = makespan(row)
            row.update(makespan=span, gap=span/plan["target"]-1)
        except (ValueError, TypeError, KeyError):
            row["process_error"] = "missing or invalid finish"
    return row


def run(args):
    jobs = list(matrix(args))
    require(bool(jobs), "empty matrix")
    manifest = args.output.removesuffix(".jsonl.gz")+".manifest.jsonl.gz"
    Path(args.output).parent.mkdir(parents=True, exist_ok=True)
    with gzip.open(manifest, "wt", encoding="utf8") as out:
        for plan, _, _ in jobs:
            print(json.dumps(plan, separators=(",", ":")), file=out)
    if args.manifest_only:
        return
    with gzip.open(args.output, "wt", encoding="utf8") as out:
        for plan, cmd, data in jobs:
            watchdog = plan["timeout_ms"]/1000+10 if plan["timeout_ms"] else 300
            row = execute(plan, cmd, data, watchdog)
            print(json.dumps(row, separators=(",", ":")), file=out, flush=True)
    summarize(args.output, manifest)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("exe")
    parser.add_argument("folder", type=Path)
    parser.add_argument("--samples", type=int, default=1)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--quality", action="store_true", help="PSPLIB only at 128 candidates")
    mode.add_argument("--wall", action="store_true", help="1/5 s PSPLIB and mixed_modes comparisons")
    parser.add_argument("--manifest-only", action="store_true", help="declare jobs without running the solver")
    parser.add_argument("--stagnation", type=int, default=128, help="ALNS stop threshold in wall runs")
    parser.add_argument("--ms", type=int, default=100)
    parser.add_argument("--output", default="build/alns.jsonl.gz")
    run(parser.parse_args())
