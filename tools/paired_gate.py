"""Run and audit a matched pair. Emit even rejected evidence before failing."""
import json
import subprocess

ALGORITHMS = ("p0-sweep-heap-v2", "p1-portfolio")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def validate(rows, budget, timeout, pending):
    require(len(rows) == 2 and tuple(r.get("algorithm") for r in rows) == ALGORITHMS,
            "expected one Legacy and one Portfolio")
    for key in ("input_digest", "goal", "budget", "timeout_ms", "build_id"):
        require(rows[0][key] == rows[1][key], f"mismatched {key}")
    for row in rows:
        require(row["budget"] == budget and row["timeout_ms"] == timeout, "incorrect limits")
        require(row["termination"] != "timeout", "timeout")
        require(row["exit_code"] == 0 and row["solve_ok"] and row["roundtrip_ok"], "run or archive failed")
        require(0 < row["verified"] <= row["candidates"] <= budget and row["violations"] == 0,
                "unverified or invalid result")
        require(row["status"] == ("partial" if pending else "feasible"), "unexpected status")
        require(row["pending_ids"] == sorted(pending) and row["pending"] == len(pending)
                and row["pending_priorities"] == {str(i): v for i, v in pending.items()}, "pending scope")


def pair(exe, args, data, budget, timeout, metadata, check, pending=None):
    rows = []
    for flags in ([], ["--portfolio"]):
        cmd = [exe, *args, "--candidates", str(budget), "--timeout-ms", str(timeout), *flags]
        process = subprocess.run(cmd, input=data, stdout=subprocess.PIPE, check=False)
        try:
            row = json.loads(process.stdout)
            if not isinstance(row, dict):
                raise ValueError()
        except ValueError:
            row = {"raw": process.stdout.decode(errors="replace")}
        row.update(metadata, exit_code=process.returncode)
        rows.append(row)
    try:
        validate(rows, budget, timeout, pending or {})
        for row in rows:
            check(row)
    except (KeyError, ValueError, TypeError) as error:
        for row in rows:
            row["pair_error"] = str(error)
        raise
    finally:
        for row in rows:
            print(json.dumps(row, separators=(",", ":")), flush=True)
