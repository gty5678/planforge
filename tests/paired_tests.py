"""Offline tests for the paired benchmark entry points."""
import contextlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from paired_gate import ALGORITHMS, pair, validate
from paired_sm import convert

BINARY = os.environ.get("PLANFORGE_BENCH", ROOT / "build/headless/planforge_engine_benchmark")


class PairTests(unittest.TestCase):
    def test_rejections(self):
        rows = [dict(algorithm=a, goal="earliest", input_digest="a", build_id="b", budget=32,
                     timeout_ms=0, termination="completed", exit_code=0, solve_ok=True,
                     roundtrip_ok=True, verified=1, candidates=1, violations=0,
                     status="feasible", pending_ids=[], pending=0, pending_priorities={})
                for a in ALGORITHMS]
        validate(rows, 32, 0, {})
        with self.assertRaises(ValueError):
            validate(rows[:1], 32, 0, {})
        for change in (dict(exit_code=23), dict(input_digest="other"), dict(status="partial"),
                       dict(roundtrip_ok=False), dict(termination="timeout"), dict(violations=1),
                       dict(timeout_ms=1), dict(goal="stable"), dict(algorithm=ALGORITHMS[0])):
            with self.subTest(change=change), self.assertRaises(ValueError):
                validate([rows[0], dict(rows[1], **change)], 32, 0, {})

    def test_failed_evidence(self):
        out = io.StringIO()
        failure = subprocess.CompletedProcess([], 23, b'{"status":"invalid","solve_ok":false}')
        with patch("paired_gate.subprocess.run", return_value=failure), contextlib.redirect_stdout(out):
            with self.assertRaises(ValueError):
                pair("fake", [], None, 32, 0, {}, lambda row: None)
        evidence = list(map(json.loads, out.getvalue().splitlines()))
        self.assertEqual(len(evidence), 2)
        for row in evidence:
            self.assertEqual(row["exit_code"], 23)
            self.assertEqual(row["status"], "invalid")
            self.assertIn("pair_error", row)

    def test_elapsed_dummies(self):
        sm = """nonrenewable : 0 N
doubly constrained : 0 D
PRECEDENCE RELATIONS:
1 1 1 2
2 1 1 3
3 1 0
***
REQUESTS/DURATIONS:
1 1 0 0 0 0 0
2 1 250 1 2 3 4
3 1 0 0 0 0 0
***
RESOURCEAVAILABILITIES:
1 2 3 4
***
"""
        for start, end in (("02T08:00", "02T12:10"), ("06T16:00", "06T20:10"),
                           ("06T15:00", "07T01:00")):
            data = convert(sm, 1).replace(b"02T08:00", start.encode())
            if end.startswith("07"):
                data = data.replace(b"250min", b"600min")
            for flags in ([], ["--portfolio"]):
                row = json.loads(subprocess.check_output([BINARY, "--stdin", "--earliest", *flags], input=data))
                self.assertEqual(row["finish"], "2026-11-" + end + ":00Z")
                self.assertEqual(row["finish"], row["activity_finish"])
                self.assertEqual(row["segments"], 4)

    def test_archived_pairs(self):
        for filename, timeout, count in (("benchmark", 0, 318), ("wall", 3000, 318), ("continuity", 0, 3)):
            archive = ROOT / f"docs/p1/{filename}.jsonl"
            with archive.open(encoding="utf8") as data:
                rows = list(map(json.loads, data))
            self.assertEqual(len(rows), 2*count)
            keys = set()
            for a, b in zip(rows[::2], rows[1::2]):
                name = a.get("case", a.get("instance"))
                self.assertEqual(name, b.get("case", b.get("instance")))
                keys.add((name, a["budget"]))
                self.assertIn(a["budget"], (32, 128, 512))
                pending = {i: 50 for i in range(1, 12)} if name == "pending" else {}
                validate([a, b], a["budget"], timeout, pending)
                if filename == "continuity":
                    self.assertEqual(a["goal"], "continuity")
                if "instance" in a:
                    for key in ("source_sha256", "archive_sha256", "reference_sha256", "reference", "target"):
                        self.assertEqual(a[key], b[key])
                    for r in (a, b):
                        self.assertEqual(r["activity_finish"], r["finish"])
                        if r["reference"] == "opt":
                            self.assertGreaterEqual(r["makespan"], r["target"])
            self.assertEqual(len(keys), count)

    def test_archived_long_cases(self):
        expected = {"j12016_1.sm": 243, "j12046_1.sm": 261, "j12051_1.sm": 265}
        with (ROOT / "docs/p1/benchmark.jsonl").open(encoding="utf8") as data:
            rows = [r for r in map(json.loads, data) if r.get("instance") in expected]
        self.assertEqual(len(rows), 18)
        for row in rows:
            self.assertEqual(row["finish"], row["activity_finish"])
            if row["algorithm"] == ALGORITHMS[0]:
                self.assertEqual(row["makespan"], expected[row["instance"]])


if __name__ == "__main__":
    unittest.main()
