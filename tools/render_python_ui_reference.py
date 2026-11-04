from __future__ import annotations
import argparse
import json
import os
from pathlib import Path
import sys
import tempfile

parser = argparse.ArgumentParser(description="Render the original Python UI using synthetic data only.")
parser.add_argument("--python-source", type=Path, required=True)
parser.add_argument("--output", type=Path, default=Path("build/ui-parity/python"))
args = parser.parse_args()
source = args.python_source.resolve()
if not (source / "construction_manager/main_window.py").is_file():
    parser.error("python-source must point to the original MM repository")
out = args.output.resolve()
out.mkdir(parents=True, exist_ok=True)
os.environ["QT_QPA_PLATFORM"] = "offscreen"
sys.path.insert(0, str(source))
from PySide6.QtWidgets import QApplication
from main import configure_font
from construction_manager.database import Database
from construction_manager.application import SchedulingService
from construction_manager.main_window import MainWindow
from construction_manager.dialogs import (
    TaskDialog, ProjectSettingsDialog, ProcessLibraryDialog, RelationsDialog,
    ResourceManagerDialog, WorkCalendarDialog, TradeManagerDialog, PathNetworkDialog, ConstraintOverviewDialog,
    CrewActualScheduleDialog, CrewCalendarDialog, WorkTemplateStepEditDialog,
)

app = QApplication([])
configure_font(app)
database_path = Path(tempfile.mkdtemp(prefix="reference-", dir=out.parent)) / "schedule.db"
db = Database(database_path)
db.update_settings("界面回归验证", "2026-11-02", required_finish="2026-11-06", auto_recalculate=False)
db.add_resource("泥瓦一班", "crew", skills=["泥瓦工"])
parent = db.add_task("住宅施工", 1, None, None, "")
before = db.add_task("墙面施工", 3, parent, None, "", trade="泥瓦工")
after = db.add_task("现场验收", .5, parent, None, "", trade="泥瓦工", task_type="inspection")
db.add_dependency(before, after, "FS", 2)
SchedulingService(db).recalculate(db.settings())
window = MainWindow(db)
window.resize(1320, 820)
window.show()
app.processEvents()
for index, name in enumerate(("tasks", "gantt", "network")):
    window.content_tabs.setCurrentIndex(index)
    app.processEvents()
    assert window.grab().save(str(out / f"{name}.png"))
for name, cls in (("project", ProjectSettingsDialog), ("templates", ProcessLibraryDialog),
                  ("relations", RelationsDialog), ("resources", ResourceManagerDialog),
                  ("calendar", WorkCalendarDialog), ("trades", TradeManagerDialog),
                  ("paths", PathNetworkDialog), ("constraints", ConstraintOverviewDialog)):
    dialog = cls(db.settings(), parent=window) if name == "project" else cls(db, parent=window)
    dialog.show()
    app.processEvents()
    assert dialog.grab().save(str(out / f"{name}.png"))
    dialog.close()
dialog = TaskDialog(db.tasks(), db.task(before), resources=db.resources(),
                    process_templates=db.process_templates(), trades=[t["name"] for t in db.trades()], parent=window)
dialog.show()
app.processEvents()
assert dialog.grab().save(str(out / "task-editor.png"))
dialog.close()
crew = next(resource for resource in db.resources() if resource["resource_type"] == "crew")
for name, dialog in (
    ("crew-work", CrewActualScheduleDialog(db, crew, window)),
    ("crew-calendar", CrewCalendarDialog(db, crew["id"], crew["name"], window)),
    ("template-step", WorkTemplateStepEditDialog(db.trade_names(), {"name": "步骤工期对照", "duration_minutes": 7, "default_trade": "泥瓦工"}, window)),
):
    dialog.show()
    app.processEvents()
    assert dialog.grab().save(str(out / f"{name}.png"))
    dialog.close()
window.close()
(out.parent / "reference.json").write_text(json.dumps({"database": str(database_path), "images": str(out)}, indent=2))
print(f"Rendered 15 Python reference windows in {out}")
