"""Offline ALNS comparison. Run from the repository root with PSPLIB SM archives."""
import argparse
import datetime
import gzip
import hashlib
import json
import re
import subprocess
import zipfile
from pathlib import Path

from paired_sm import convert, require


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


def run(args, out):
    for name, flags, data, meta in cases(args.folder, args.samples):
        if args.quality and not meta:
            continue
        print(name, flags, flush=True)
        matrix = [(32, 0), (128, 0), (512, 0), (100000, args.ms)]
        if name.startswith("examples/") or name in ("pending", "event_stock_space"):
            matrix = [(128, 0)]
        if args.quality:
            matrix = [(128, 0)]
        for budget, ms in matrix:
            profiles = [[], ["--portfolio"], ["--alns", "--fixed"], ["--alns"]]
            if args.quality:
                profiles = [["--portfolio"], ["--alns", "--fixed"], ["--alns"]]
            elif budget == 128 and (meta or name == "mixed_modes"):
                ops = ["random", "chain", "capacity"] + ([] if meta else ["mode", "crew"])
                profiles.extend(["--alns", "--exclude", op] for op in ops)
            baseline = None
            for profile in profiles:
                for seed in (range(1, 6) if "--alns" in profile else [0]):
                    cmd = [args.exe, *flags, *profile, "--search-seed", str(seed),
                           "--candidates", str(budget), "--timeout-ms", str(ms)]
                    row = json.loads(subprocess.check_output(cmd, input=data))
                    require(row["solve_ok"] and row["roundtrip_ok"] and not row["violations"], name)
                    require(row["candidates"] <= budget and row["valid"] == row["verified"], name)
                    key = (row["input_digest"], row["goal"], row["status"], row["pending_ids"])
                    baseline = baseline or key
                    require(key == baseline, f"unmatched {name} {key}")
                    row.update(meta, instance=name)
                    if meta:
                        require(row["finish"] == row["activity_finish"] and row["status"] == "feasible", name)
                        finish = datetime.datetime.fromisoformat(row["finish"].replace("Z", "+00:00"))
                        span = (finish.replace(tzinfo=None)-datetime.datetime(2026, 11, 2, 8)).total_seconds()/60
                        require(span.is_integer() and (meta["reference"] != "opt" or span >= meta["target"]), name)
                        row.update(makespan=int(span), gap=span/meta["target"]-1)
                    print(json.dumps(row, separators=(",", ":")), file=out, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("exe")
    parser.add_argument("folder", type=Path)
    parser.add_argument("--samples", type=int, default=1)
    parser.add_argument("--quality", action="store_true", help="PSPLIB only at 128 candidates")
    parser.add_argument("--ms", type=int, default=100)
    parser.add_argument("--output", default="docs/p2/raw.jsonl.gz")
    options = parser.parse_args()
    with gzip.open(options.output, "wt", encoding="utf8") as stream:
        run(options, stream)
