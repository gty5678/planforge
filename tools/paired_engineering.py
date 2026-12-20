"""Paired engineering cases. Run from the repository root."""
import argparse
from pathlib import Path

from paired_gate import pair, require


def measure(options, name, args, data=None):
    pending = {i: 50 for i in range(1, 12)} if name == "pending" else {}

    def check(row):
        if name.startswith("examples/levels/L5.1-"):
            require(row["actuals"]["1"] == ["2026-12-07T08:00:00Z", "2026-12-07T15:00:00Z"],
                    "completed excavation dates changed")
        if name == "continuity":
            require(row["goal"] == "continuity", "objective changed")

    for budget in (32, 128, 512):
        pair(options.exe, args, data, budget, options.timeout_ms, {"case": name}, check, pending)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("exe")
    parser.add_argument("--timeout-ms", type=int, default=0)
    parser.add_argument("--continuity", action="store_true", help="run the additional continuity matrix only")
    options = parser.parse_args()
    examples = Path("examples")
    if options.continuity:
        data = (examples / "construction.pfl").read_bytes().replace(b"objective=earliest", b"objective=continuity")
        measure(options, "continuity", ["--stdin"], data)
    else:
        files = [*examples.glob("levels/L[345]*.pfl"), *examples.glob("progressive-*.pfl"),
                 examples / "construction.pfl"]
        require(len(files) == 18, "engineering fixture set changed")
        for path in sorted(files):
            measure(options, path.as_posix(), ["--stdin"], path.read_bytes())
        for n in (30, 100, 300, 1000):
            measure(options, f"floors-{n}", ["--scenario", "floors", "--earliest", "--size", str(n)])
        for case in ("pending", "mixed_modes", "wide", "event_stock_space"):
            measure(options, case, ["--scenario", case, "--earliest"])
