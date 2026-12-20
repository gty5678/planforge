"""Offline paired PSPLIB SM benchmark. Pass benchmark executable and archive directory."""
import argparse
import datetime
import hashlib
import re
import zipfile
from pathlib import Path

from paired_gate import pair, require


def convert(data, n):
    def rows(section):
        for line in data.split(section, 1)[1].split("***", 1)[0].splitlines():
            if re.match(r"^\s*\d", line):
                yield list(map(int, line.split()))

    require(re.search(r"nonrenewable\s*:\s*0 ", data), "invalid single-mode input")
    require(re.search(r"doubly constrained\s*:\s*0 ", data), "invalid single-mode input")
    caps, = rows("RESOURCEAVAILABILITIES:")
    require(len(caps) == 4, "invalid single-mode input")
    lines = ["[FORMAT]", "version=1", "[PROJECT]", 'name="RCPSP"',
             "start=2026-11-02T08:00", "objective=earliest", "pool=explicit", "[RESOURCES]"]
    for i, cap in enumerate(caps, 1):
        lines.append(f'E{i} name="R{i}" type=equipment capacity={cap}')
    lines.append("[TASKS]")
    needs = ["[REQUIREMENTS]"]
    jobs = list(rows("REQUESTS/DURATIONS:"))
    require(len(jobs) == n + 2, "invalid single-mode input")
    for expected, (i, mode, d, *usage) in enumerate(jobs, 1):
        require(i == expected and mode == 1 and len(usage) == len(caps), "invalid single-mode input")
        if i in (1, n+2):
            require(not d and not any(usage), "invalid single-mode input")
            continue
        require(d > 0, "invalid single-mode input")
        lines.append(f'T{i} name="J{i}" duration={d}min calendar=elapsed crew_required=false')
        for k, demand in enumerate(usage, 1):
            require(0 <= demand <= caps[k-1], "invalid single-mode input")
            if demand:
                needs.append(f"T{i} E{k} demand={demand} occupancy=full")
    lines.extend(["[EVENTS]", 'EV1 name="Source" status=derived calendar=elapsed',
                  f'EV{n+2} name="Sink" status=derived calendar=elapsed', *needs, "[DEPENDENCIES]"])

    def ref(i):
        return ("EV" if i in (1, n+2) else "T") + str(i)

    links = list(rows("PRECEDENCE RELATIONS:"))
    require(len(links) == len(jobs), "invalid single-mode input")
    for expected, (i, modes, count, *targets) in enumerate(links, 1):
        require(i == expected, "invalid single-mode input")
        require(modes == 1 and count == len(targets) and all(i < j <= n+2 for j in targets), "invalid single-mode input")
        lines.extend(f"{ref(i)} -> {ref(j)}" for j in targets)
    return ("\n".join(lines)+"\n").encode()


def run(exe, folder, full=False, timeout=0):
    for n in (30, 60, 90, 120):
        kind = "opt" if n == 30 else "hrs"
        archive = folder / f"j{n}.zip"
        refs = archive.with_suffix("." + kind).read_bytes()
        answers = {(int(a), int(b)): int(c) for a, b, c in
                   re.findall(rb"^[ \t]*(\d+)\s+(\d+)\s+(\d+)\s", refs, re.M)}
        digest = hashlib.sha256(archive.read_bytes()).hexdigest()
        expected = 600 if n == 120 else 480
        require(len(answers) == expected and min(answers.values()) > 0, "invalid reference table")
        with zipfile.ZipFile(archive) as z:
            files = sorted(k for k in z.namelist() if k.lower().endswith(".sm"))
            require(len(files) == expected, "incomplete archive")
            sample = files if full else [files[i * len(files)//20] for i in range(20)]
            for name in sample:
                a, b = map(int, re.search(fr"j{n}(\d+)_(\d+)", name, re.I).groups())
                raw = z.read(name)
                pfl = convert(raw.decode("latin1"), n)
                target = answers[a, b]
                metadata = dict(instance=name, family=n, reference=kind, target=target,
                                mapping="elapsed-dummies-v2", archive_sha256=digest,
                                source_sha256=hashlib.sha256(raw).hexdigest(),
                                reference_sha256=hashlib.sha256(refs).hexdigest())

                def check(row):
                    require(row["goal"] == "earliest", "SM needs Earliest")
                    require(row["finish"] == row["activity_finish"], "dummy changed real finish")
                    start = datetime.datetime(2026, 11, 2, 8)
                    finish = datetime.datetime.fromisoformat(row["finish"].replace("Z", "+00:00"))
                    span = (finish.replace(tzinfo=None) - start).total_seconds()/60
                    require(span.is_integer() and span > 0, "invalid makespan")
                    require(kind != "opt" or span >= target, "makespan below proven optimum")
                    row.update(makespan=int(span), gap=span/target-1)

                for budget in (32, 128, 512):
                    pair(exe, ["--stdin", "--earliest"], pfl, budget, timeout, metadata, check)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("exe")
    parser.add_argument("folder", type=Path)
    parser.add_argument("--all", action="store_true")
    parser.add_argument("--timeout-ms", type=int, default=0)
    args = parser.parse_args()
    run(args.exe, args.folder, args.all, args.timeout_ms)
