"""Exercise the JSONL gate against a built headless engine benchmark."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
BINARY = os.environ.get('PLANFORGE_BENCH', ROOT / 'build/headless/planforge_engine_benchmark')
RUNNER = ROOT / 'tools/run_engine_bench.py'


class BenchmarkGate(unittest.TestCase):
    def test_pairing(self):
        cmd = [BINARY, '--scenario', 'chain_1k', '--size', '4']
        canonical = subprocess.check_output(cmd + ['--dump-input']).replace(b'\r\n', b'\n')
        row = json.loads(subprocess.check_output(cmd))
        self.assertEqual(hashlib.sha256(canonical).hexdigest(), row['input_digest'])
        changed = canonical.replace(b'lag_days=0 ', b'lag_days=1 ', 1)
        self.assertNotEqual(changed, canonical)
        with tempfile.TemporaryDirectory() as directory:
            left, right = (Path(directory) / name for name in ('before', 'after'))

            def compare(a, b):
                left.write_text(json.dumps(a))
                right.write_text(json.dumps(b))
                return subprocess.run([sys.executable, RUNNER, '--compare', left, right],
                                      capture_output=True, text=True)

            self.assertEqual(compare(row, row).returncode, 0)
            for delta in ({'input_digest': hashlib.sha256(changed).hexdigest()},
                          {'quality_digest': 'changed'}, {'roundtrip_ok': False},
                          {'solve_ok': False}, {'sample': 2}):
                with self.subTest(delta=delta):
                    self.assertNotEqual(compare(row, dict(row, **delta)).returncode, 0)
            timed = dict(row, timeout_ms=10)
            transition = compare(dict(timed, status='invalid', termination='timeout'), timed)
            self.assertEqual(transition.returncode, 0)
            self.assertIn('unknown → complete', transition.stdout)


if __name__ == '__main__':
    unittest.main()
