"""Offline paired PSPLIB SM benchmark. Pass benchmark executable and archive directory."""
import datetime
import hashlib
import json
import re
import subprocess
import sys
import zipfile
from pathlib import Path


def convert(data, n):
    def rows(section):
        for line in data.split(section, 1)[1].split("***", 1)[0].splitlines():
            if re.match(r"^\s*\d", line):
                yield list(map(int, line.split()))

    assert re.search(r"nonrenewable\s*:\s*0 ", data)
    assert re.search(r"doubly constrained\s*:\s*0 ", data)
    caps, = rows("RESOURCEAVAILABILITIES:")
    assert len(caps) == 4
    lines = ["[FORMAT]", "version=1", "[PROJECT]", 'name="RCPSP"',
             "start=2026-11-02T08:00", "objective=earliest", "pool=explicit", "[RESOURCES]"]
    for i, cap in enumerate(caps, 1):
        lines.append(f'E{i} name="R{i}" type=equipment capacity={cap}')
    lines.append("[TASKS]")
    needs = ["[REQUIREMENTS]"]
    jobs = list(rows("REQUESTS/DURATIONS:"))
    assert len(jobs) == n + 2
    for expected, (i, mode, d, *usage) in enumerate(jobs, 1):
        assert i == expected and mode == 1 and len(usage) == len(caps)
        if i in (1, n+2):
            assert not d and not any(usage)
            continue
        assert d > 0
        lines.append(f'T{i} name="J{i}" duration={d}min calendar=elapsed crew_required=false')
        for k, demand in enumerate(usage, 1):
            assert 0 <= demand <= caps[k-1]
            if demand:
                needs.append(f"T{i} E{k} demand={demand} occupancy=full")
    lines.extend(["[EVENTS]", 'EV1 name="Source" status=derived',
                  f'EV{n+2} name="Sink" status=derived', *needs, "[DEPENDENCIES]"])

    def ref(i):
        return ("EV" if i in (1, n+2) else "T") + str(i)

    links = list(rows("PRECEDENCE RELATIONS:"))
    assert len(links) == len(jobs)
    for i, modes, count, *targets in links:
        assert modes == 1 and count == len(targets)
        lines.extend(f"{ref(i)} -> {ref(j)}" for j in targets)
    return ("\n".join(lines)+"\n").encode()


def run(exe, folder):
    for n in (30, 60, 90, 120):
        kind = "opt" if n == 30 else "hrs"
        archive = folder / f"j{n}.zip"
        refs = archive.with_suffix("." + kind).read_bytes()
        answers = {(int(a), int(b)): int(c) for a, b, c in
                   re.findall(rb"^[ \t]*(\d+)\s+(\d+)\s+(\d+)\s", refs, re.M)}
        digest = hashlib.sha256(archive.read_bytes()).hexdigest()
        with zipfile.ZipFile(archive) as z:
            files = sorted(k for k in z.namelist() if k.lower().endswith(".sm"))
            sample = files if "--all" in sys.argv[3:] else [files[i * len(files)//20] for i in range(20)]
            for name in sample:
                a, b = map(int, re.search(fr"j{n}(\d+)_(\d+)", name, re.I).groups())
                raw = z.read(name)
                pfl = convert(raw.decode("latin1"), n)
                for budget in (32, 128, 512):
                    for flags in ([], ["--portfolio"]):
                        output = subprocess.check_output([exe, "--stdin", "--earliest",
                                                          "--candidates", str(budget), *flags], input=pfl)
                        row = json.loads(output)
                        start = datetime.datetime(2026, 11, 2, 8)
                        end = datetime.datetime.fromisoformat(row["finish"]).replace(tzinfo=None)
                        span = (end-start).total_seconds()/60
                        assert row["status"] == "feasible" and span.is_integer()
                        target = answers[a, b]
                        row.update(instance=name, family=n, reference=kind, target=target,
                                   makespan=int(span), gap=span/target-1,
                                   archive_sha256=digest, source_sha256=hashlib.sha256(raw).hexdigest(),
                                   reference_sha256=hashlib.sha256(refs).hexdigest())
                        print(json.dumps(row, separators=(",", ":")), flush=True)


if __name__ == "__main__":
    run(sys.argv[1], Path(sys.argv[2]))
