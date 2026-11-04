"""Record additional synthetic cases found during line-by-line migration review."""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import sys

parser = argparse.ArgumentParser()
parser.add_argument("--python-source", type=Path, required=True)
args = parser.parse_args()
source = args.python_source.resolve()
sys.path.insert(0, str(source))
from construction_manager.scheduling.engine import calculate_schedule_details
from construction_manager.work_calendar import WorkCalendar
from construction_manager.scheduling.critical_path import critical_path

records = []
for unit in ("workday", "calendar_day"):
    for relation in ("FS", "SS", "FF", "SF"):
        tasks = [
            {"id": index, "name": f"活动{index}", "duration": 1 / 8,
             "duration_minutes": 60, "task_type": "inspection", "parent_id": None}
            for index in range(1, 6)
        ]
        dependencies = [
            {"predecessor_id": index, "successor_id": index + 1,
             "relation_type": relation, "lag_days": .001, "lag_unit": unit}
            for index in range(1, 5)
        ]
        calendar = WorkCalendar()
        assignments = {}
        dates, reasons = calculate_schedule_details(
            tasks, dependencies, "2026-11-02", calendar=calendar,
            crew_assignments_out=assignments,
        )
        records.append({
            "name": f"fractional_lag_chain_{relation}_{unit}",
            "tasks": tasks, "dependencies": dependencies, "project_start": "2026-11-02",
            "expected": {"dates": dates, "reasons": reasons, "crew_assignments": assignments},
        })

for driver in ("process", "resource", "availability", "finish"):
    for delta in ("59.900", "60.900"):
        second = "09:00:59.900" if delta == "59.900" else "09:01:00.900"
        tasks = [
            {"id": 1, "name": "前项", "duration_minutes": 60, "task_type": "inspection", "parent_id": None,
             "calculated_start": "2026-11-02T08:00:00", "calculated_finish": "2026-11-02T09:00:00"},
            {"id": 2, "name": "后项", "duration_minutes": 60, "task_type": "inspection", "parent_id": None,
             "calculated_start": f"2026-11-02T{second}", "calculated_finish": "2026-11-02T11:00:00"},
        ]
        dependencies = []
        shared = {"id": 1, "name": "设备", "resource_type": "equipment", "capacity": 1}
        if driver == "process":
            dependencies = [{"predecessor_id": 1, "successor_id": 2, "relation_type": "FS"}]
        elif driver == "resource":
            for task in tasks:
                task["resources"] = [dict(shared)]
        elif driver == "availability":
            tasks[0].update(task_type="milestone", duration_minutes=0, calculated_start="2026-11-02T09:00:00")
            tasks[1]["resources"] = [dict(shared, activation_event_id=1)]
        else:
            tasks[0]["calculated_finish"] = "2026-11-02T10:00:00"
            tasks[1]["calculated_start"] = "2026-11-02T08:00:00"
            tasks[1]["calculated_finish"] = "2026-11-02T10:" + ("00:59.900" if delta == "59.900" else "01:00.900")
        driving = set()
        ids, process = critical_path(tasks, dependencies, WorkCalendar(), driving_relations_out=driving)
        records.append({
            "kind": "critical", "name": f"critical_tolerance_{driver}_{delta}",
            "tasks": tasks, "dependencies": dependencies,
            "expected": {"task_ids": sorted(ids), "process_links": sorted(process), "driving_links": sorted(driving)},
        })

destination = Path(__file__).resolve().parents[1] / "tests/fixtures"
(destination / "line_review_scheduler.json").write_text(
    json.dumps(records, ensure_ascii=False, indent=2) + "\n", encoding="utf-8",
)
files = ("scheduling/engine.py", "scheduling/timing.py", "scheduling/critical_path.py", "work_calendar.py")
(destination / "line_review_provenance.json").write_text(json.dumps({
    "source_sha256": {name: hashlib.sha256((source / "construction_manager" / name).read_bytes()).hexdigest() for name in files},
    "cases": len(records),
}, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
print(f"Recorded {len(records)} synthetic scheduling cases")
