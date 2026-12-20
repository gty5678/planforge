"""Append paired engineering cases to the offline SM results, from the repository root."""
import json
import subprocess
import sys
from pathlib import Path


def measure(name, args, data=None):
    for budget in (32, 128, 512):
        for flags in ([], ["--portfolio"]):
            cmd = [sys.argv[1], *args, "--candidates", str(budget), *flags]
            process = subprocess.run(cmd, input=data, stdout=subprocess.PIPE, check=False)
            if not process.stdout:
                raise RuntimeError((name, cmd, process.returncode))
            row = json.loads(process.stdout)
            row.update(case=name, exit_code=process.returncode)
            print(json.dumps(row, separators=(",", ":")), flush=True)


if __name__ == "__main__":
    examples = Path("examples")
    files = [*examples.glob("levels/L[345]*.pfl"), *examples.glob("progressive-*.pfl"),
             examples / "construction.pfl"]
    for path in sorted(files):
        measure(path.as_posix(), ["--stdin"], path.read_bytes())
    for n in (30, 100, 300, 1000):
        measure(f"floors-{n}", ["--scenario", "floors", "--earliest", "--size", str(n)])
    for case in ("pending", "mixed_modes", "wide", "event_stock_space"):
        measure(case, ["--scenario", case, "--earliest"])
