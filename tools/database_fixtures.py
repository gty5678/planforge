"""Generate synthetic database migration oracles using the Python reference."""
from __future__ import annotations

import json
from pathlib import Path
import sqlite3
import sys
import tempfile
from contextlib import closing

sys.path.insert(0, sys.argv[1])
from construction_manager.database import Database

destination = Path(__file__).resolve().parents[1] / "tests/fixtures/database"
destination.mkdir(parents=True, exist_ok=True)

def snapshot(path):
    with closing(sqlite3.connect(path)) as c:
        c.row_factory = sqlite3.Row
        result = {}
        names = [r[0] for r in c.execute("SELECT name FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%' ORDER BY name")]
        for name in names:
            columns = {r['name']: {'type': r['type'], 'notnull': r['notnull'], 'default': r['dflt_value'], 'pk': r['pk']} for r in c.execute(f'PRAGMA table_info({name})')}
            rows = [{k:v for k,v in dict(r).items() if k not in ('created_at', 'updated_at')} for r in c.execute(f'SELECT * FROM {name}')]
            rows.sort(key=lambda r: json.dumps(r, sort_keys=True, ensure_ascii=False))
            result[name] = {'columns': columns, 'rows': rows}
        return result

with tempfile.TemporaryDirectory() as temporary:
    for case in ('current', 'legacy', 'empty_legacy'):
        path = Path(temporary) / (case + '.db')
        if case == 'empty_legacy':
            with closing(sqlite3.connect(path)) as c:
                c.execute('CREATE TABLE schedule_settings(id INTEGER PRIMARY KEY, plan_name TEXT NOT NULL, project_start TEXT NOT NULL)')
                c.execute("INSERT INTO schedule_settings VALUES(1,'旧计划','2026-09-01')")
                c.execute('CREATE TABLE dependencies(id INTEGER PRIMARY KEY, predecessor_id INTEGER NOT NULL, successor_id INTEGER NOT NULL, relation_type TEXT NOT NULL)')
                c.commit()
        else:
            db = Database(path)
            with db.session() as c:
                c.execute("UPDATE schedule_settings SET project_start='2026-09-01'")
            a = db.add_task("基础 '施工'; --", 1.5, None, '2026-09-02', '保留说明', trade='自定义工种')
            b = db.add_task('后续任务', .5, a, None, '')
            db.add_dependency(a,b,'FF',2,lag_unit='workday')
            db.save_calendar_exception('2026-09-03',False,'停工')
            if case == 'legacy':
                with db.session() as c:
                    c.execute('ALTER TABLE tasks ADD COLUMN calculated_start TEXT')
                    c.execute('ALTER TABLE tasks ADD COLUMN calculated_finish TEXT')
                    c.execute('ALTER TABLE tasks ADD COLUMN calculated_crew_id INTEGER')
                    c.execute("ALTER TABLE tasks ADD COLUMN schedule_reason TEXT NOT NULL DEFAULT ''")
                    c.execute("UPDATE tasks SET calculated_start='2026-09-02T08:00', calculated_finish='2026-09-03T12:00', schedule_reason='旧排程' WHERE id=?",(b,))
                    c.execute('ALTER TABLE dependencies DROP COLUMN lag_unit')
                    c.execute('ALTER TABLE schedule_settings DROP COLUMN weekend_working')
                    c.execute('ALTER TABLE tasks DROP COLUMN duration_minutes')
            else:
                db.save_calculated_dates({b:('2026-09-02T08:00','2026-09-02T12:00')},name='初次排程')
        with closing(sqlite3.connect(path)) as c:
            dump = '\n'.join(line for line in c.iterdump() if line not in ('BEGIN TRANSACTION;','COMMIT;'))
        (destination / (case+'.sql')).write_text(dump,encoding='utf-8')
        Database(path)
        (destination / (case+'.json')).write_text(json.dumps(snapshot(path),ensure_ascii=False,indent=2),encoding='utf-8')
        print('Generated', case)
