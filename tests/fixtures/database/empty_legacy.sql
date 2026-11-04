CREATE TABLE dependencies(id INTEGER PRIMARY KEY, predecessor_id INTEGER NOT NULL, successor_id INTEGER NOT NULL, relation_type TEXT NOT NULL);
CREATE TABLE schedule_settings(id INTEGER PRIMARY KEY, plan_name TEXT NOT NULL, project_start TEXT NOT NULL);
INSERT INTO "schedule_settings" VALUES(1,'旧计划','2026-09-01');