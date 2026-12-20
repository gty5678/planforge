"""Negative controls for the offline matrix and its native benchmark adapter."""
import contextlib
import gzip
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/"tools"))
from alns_bench import execute
from alns_summary import HISTORICAL, audit, summarize, transition, validate, key, report

ARCHIVE = ROOT/"docs/p2/quality.jsonl.gz"


class MatrixTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with gzip.open(ARCHIVE) as f:
            cls.rows = list(map(json.loads, f))

    def check_data(self, rows):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)/"rows.gz"
            with gzip.open(path, "wt") as f:
                for row in rows:
                    print(json.dumps(row), file=f)
            return audit(path, HISTORICAL)

    def test_original(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            summarize(ARCHIVE, HISTORICAL)
        self.assertIn("all 400 ", out.getvalue())
        self.assertIn("149 251 0", out.getvalue())

    def test_reject(self):
        rows = self.rows
        for reason, changed in [
            ("missing", rows[11:]), ("missing", [r for r in rows if r["family"] != 120]),
            ("missing", []), ("duplicate", rows+rows[:1]),
            ("unexpected", [rows[0], dict(rows[1], search_seed=99), *rows[2:]]),
            ("mixed builds", [dict(rows[0], build_id="other"), *rows[1:]]),
            ("invalid candidate", [dict(rows[0], valid=0), *rows[1:]]),
            ("mismatch", [dict(rows[0], reference="hrs"), *rows[1:]])]:
            with self.subTest(reason=reason, size=len(changed)):
                expected, _, _, errors = self.check_data(changed)
                self.assertEqual(len(expected), 880)
                self.assertTrue(any(reason in e for e in errors))

    def test_states(self):
        full = self.rows[0]
        partial = dict(full, status="partial", pending=1, pending_ids=[2], finish="")
        other = dict(partial, pending_ids=[3])
        timed = dict(full, termination="timeout", timeout_ms=100, status="invalid",
                     verified=0, valid=0, solve_ok=False, violations=1)
        for row in (partial, other, timed):
            validate({}, row)
        self.assertEqual(transition(partial, full), "partial->full")
        self.assertEqual(transition(full, partial), "full->partial")
        self.assertEqual(transition(partial, other), "partial_changed")
        self.assertEqual(transition(timed, full), "no_verified->full")
        expected, seen, valid, errors = self.check_data([partial, *self.rows[1:]])
        self.assertFalse(errors)
        self.assertEqual(len(valid), 880)
        self.assertEqual(len(seen), len(expected))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            report(expected, seen, valid)
        self.assertIn("'partial->full': 5", out.getvalue())
        self.assertIn("79 / 80", out.getvalue())
        self.assertIn("full->full finish earlier/equal/later", out.getvalue())

    def test_process(self):
        plan = dict(instance="test", goal="stable", budget=32, timeout_ms=100, algorithm="p1-portfolio")
        for code, timeout, reason in [("import time; time.sleep(10)", .1, "watchdog"),
                                      ("print('oops')", 10, "invalid JSON"),
                                      ("import sys; sys.exit(3)", 10, "invalid JSON")]:
            row = execute(plan, [sys.executable, "-c", code], None, timeout)
            self.assertEqual(key(row), key(plan))
            self.assertEqual(row["process_error"], reason)
            if "exit" in code:
                self.assertEqual(row["exit_code"], 3)
            with self.assertRaises(ValueError):
                validate(plan, row)

    def test_nonzero_json(self):
        plan = dict(instance="test", goal="stable", budget=32, timeout_ms=100, algorithm="p1-portfolio")
        code = f"print({json.dumps(plan)!r}); raise SystemExit(7)"
        row = execute(plan, [sys.executable, "-c", code], None, 10)
        self.assertEqual(row["exit_code"], 7)
        self.assertEqual(row["process_error"], "nonzero exit")
        with self.assertRaises(ValueError):
            validate(plan, row)

    def test_pending_stdin(self):
        exe = os.environ.get("PLANFORGE_BENCH", ROOT/"build/headless/planforge_engine_benchmark")
        cmd = [exe, "--scenario", "pending", "--size", "2"]
        opts = ["--alns", "--candidates", "32", "--repeat", "1"]
        data = subprocess.check_output(cmd+["--dump-input"])
        direct = json.loads(subprocess.check_output(cmd+opts))
        piped = json.loads(subprocess.check_output([exe, "--stdin", *opts], input=data))
        for field in ("input_digest", "status", "pending_ids", "candidates", "verified", "quality_digest"):
            self.assertEqual(direct[field], piped[field])
        for row in (direct, piped):
            self.assertTrue(row["solve_ok"] and row["expectation_ok"] and row["roundtrip_ok"])
            self.assertEqual(row["status"], "partial")
            self.assertEqual(row["pending_ids"], [1, 2, 3])


if __name__ == "__main__":
    unittest.main()
