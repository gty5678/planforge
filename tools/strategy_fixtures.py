"""Deterministic cross-strategy reference cases; synthetic data only."""
from __future__ import annotations
import argparse
import copy
import json
from pathlib import Path
import random
import sys

parser = argparse.ArgumentParser()
parser.add_argument("--python-source", type=Path, required=True)
args = parser.parse_args()
sys.path.insert(0, str(args.python_source.resolve()))
from construction_manager.scheduling.engine import calculate_schedule_details
from construction_manager.work_calendar import WorkCalendar

records = []
for seed in range(24):
    rng = random.Random(seed)
    crews = [{"id": n, "name": f"班组{n}", "resource_type": "crew", "skills": ["杂工"], "capacity": 1} for n in (1, 2)]
    space = {"id": 3, "name": "共享作业面", "resource_type": "workface", "capacity": 1}
    tasks = [{"id": n, "name": f"工序{n}", "duration_minutes": 480, "task_type": "work", "parent_id": None} for n in (10, 11)]
    for index in range(6):
        task = {"id": index + 1, "name": f"活动{index + 1}", "parent_id": 10 + index // 3,
                "task_type": "work", "duration_minutes": rng.choice((60, 120, 240, 480)),
                "trade": "杂工", "crew_required": True, "priority": rng.choice((40, 50, 60)),
                "sort_order": index * 10, "resources": [copy.deepcopy(space)] if index % 2 == 0 else []}
        if seed % 3 == 0:
            task.update(calculated_start=f"2026-11-0{2+index}T08:00", calculated_finish=f"2026-11-0{2+index}T17:00", calculated_crew_id=index % 2 + 1)
        tasks.append(task)
    dependencies = [{"predecessor_id": n, "successor_id": n+3, "relation_type": rng.choice(("FS", "SS", "FF", "SF")),
                     "lag_days": rng.choice((0, .5, 1)), "lag_unit": rng.choice(("workday", "calendar_day"))} for n in (1, 2, 3)]
    if seed % 4 == 0:
        tasks.append({"id": 20, "name": "待确认事件", "task_type": "milestone", "duration_minutes": 0, "event_status": "pending", "parent_id": None})
        dependencies.append({"predecessor_id": 20, "successor_id": 6, "relation_type": "FS"})
    for goal in ("stable", "earliest", "continuity"):
        options = {"optimization_goal": goal, "crew_max_daily_hours": 6, "crew_max_consecutive_days": 2,
                   "resource_leveling_mode": "allow_overload" if seed % 5 == 0 else "delay"}
        record = {"name": f"strategy_seed_{seed}_{goal}", "tasks": copy.deepcopy(tasks), "dependencies": dependencies,
                  "available_resources": crews + [space], "project_start": "2026-11-02", "options": options}
        assignments = {}
        try:
            dates, reasons = calculate_schedule_details(copy.deepcopy(tasks), copy.deepcopy(dependencies), "2026-11-02",
                calendar=WorkCalendar(), available_resources=copy.deepcopy(crews + [space]), crew_assignments_out=assignments, **options)
            record["expected"] = {"dates": dates, "reasons": reasons, "crew_assignments": assignments}
        except Exception as error:
            record["error"] = str(error)
        records.append(record)
destination = Path(__file__).resolve().parents[1] / "tests/fixtures/strategy_scheduler.json"
destination.write_text(json.dumps(records, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
print(f"Recorded {len(records)} strategy reference calls")
