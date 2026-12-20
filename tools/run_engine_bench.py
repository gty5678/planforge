"""Run each fixture in a fresh process or compare paired JSONL runs."""
import argparse
import json
import math
import statistics
import subprocess
import sys
from contextlib import ExitStack
from collections import defaultdict

CASES = dict(chain_1k=[1000], chain_10k=[10000], dense_equipment=[50, 200, 1000],
             event_stock_space=[300], wide=[1000, 10000], dag=[1000], layered=[1000], overlap=[300],
             crew1=[100], crew4=[100], crew16=[100], calendar=[50], reverse=[100],
             pending=[10], modes=[10, 20, 50])


def read(path):
    rows = defaultdict(list)
    with open(path) as f:
        for line in f:
            row = json.loads(line)
            key = tuple(row[k] for k in ('scenario', 'size', 'seed', 'input_digest',
                                         'goal', 'budget', 'timeout_ms'))
            rows[key].append(row)
    return rows


def compare(paths):
    left, right = map(read, paths)
    if left.keys() != right.keys():
        raise ValueError("unpaired fixtures")
    fields = 'status termination scheduled pending_ids finish subset_finish switches idle_ms start_deviation_ms finish_deviation_ms crew_changes violations quality_digest'.split()
    print('| Fixture | Size | Seed | Median before → after (ms) | p95 before → after (ms) | Δ | Quality matches |')
    print('|---|---:|---:|---:|---:|---:|---:|')
    for key, a in left.items():
        b = right[key]
        if len(a) != len(b):
            raise ValueError("unpaired samples")
        matches = sum(all(x[k] == y[k] for k in fields) for x, y in zip(a, b))
        def stats(rows):
            times = sorted(r['elapsed_ms'] for r in rows)
            return statistics.median(times), times[math.ceil(.95*len(times))-1]
        m, p = stats(a)
        n, q = stats(b)
        print(f'| {key[0]} | {key[1]} | {key[2]} | {m:.3f} → {n:.3f} | {p:.3f} → {q:.3f} | {n/m-1:+.1%} | {matches}/{len(a)} |')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary', default='build/headless/planforge_engine_benchmark')
    parser.add_argument('--compare', nargs=2)
    parser.add_argument('--paired', nargs=3, metavar=('REFERENCE', 'BEFORE', 'AFTER'),
                        help='Run a reference binary immediately before each current fixture')
    parser.add_argument('--seed', type=int, nargs='+', default=[42])
    parser.add_argument('--candidates', type=int, default=32)
    parser.add_argument('--timeout-ms', type=int, default=0)
    args = parser.parse_args()
    if args.compare:
        compare(args.compare)
    else:
        with ExitStack() as stack:
            runs = [(args.binary, sys.stdout)]
            if args.paired:
                reference, before, after = args.paired
                runs = [(binary, stack.enter_context(open(path, 'w')))
                        for binary, path in [(reference, before), (args.binary, after)]]
            for seed in args.seed:
                for name, sizes in CASES.items():
                    for size in sizes:
                        for binary, output in runs:
                            subprocess.run([binary, '--scenario', name, '--size', str(size),
                                            '--seed', str(seed), '--repeat', '5', '--candidates',
                                            str(args.candidates), '--timeout-ms', str(args.timeout_ms)],
                                           check=True, stdout=output)
