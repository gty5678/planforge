CREATE TABLE calendar_exceptions (
            exception_date TEXT PRIMARY KEY,
            is_working INTEGER NOT NULL CHECK (is_working IN (0, 1)),
            name TEXT NOT NULL DEFAULT ''
        );
INSERT INTO "calendar_exceptions" VALUES('2026-09-03',0,'停工');
CREATE TABLE crew_calendar_exceptions (
            resource_id INTEGER NOT NULL,
            exception_date TEXT NOT NULL,
            is_working INTEGER NOT NULL CHECK (is_working IN (0, 1)),
            name TEXT NOT NULL DEFAULT '',
            PRIMARY KEY (resource_id, exception_date),
            FOREIGN KEY (resource_id) REFERENCES resources(id) ON DELETE CASCADE
        );
CREATE TABLE crew_skills (
            resource_id INTEGER NOT NULL,
            trade TEXT NOT NULL,
            PRIMARY KEY (resource_id, trade),
            FOREIGN KEY (resource_id) REFERENCES resources(id) ON DELETE CASCADE
        );
CREATE TABLE dependencies (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            predecessor_id INTEGER NOT NULL,
            successor_id INTEGER NOT NULL,
            relation_type TEXT NOT NULL CHECK (relation_type IN ('FS', 'SS', 'FF', 'SF')),
            lag_days INTEGER NOT NULL DEFAULT 0 CHECK (lag_days >= 0),
            lag_unit TEXT NOT NULL DEFAULT 'calendar_day' CHECK (lag_unit IN ('workday', 'calendar_day')),
            constraint_category TEXT NOT NULL DEFAULT 'process',
            source_type TEXT NOT NULL DEFAULT 'manual',
            template_relation_id INTEGER,
            work_template_step_relation_id INTEGER,
            FOREIGN KEY (predecessor_id) REFERENCES tasks(id) ON DELETE CASCADE,
            FOREIGN KEY (successor_id) REFERENCES tasks(id) ON DELETE CASCADE,
            FOREIGN KEY (template_relation_id) REFERENCES process_template_dependencies(id) ON DELETE CASCADE,
            FOREIGN KEY (work_template_step_relation_id) REFERENCES work_template_step_dependencies(id) ON DELETE CASCADE,
            CHECK (predecessor_id <> successor_id),
            UNIQUE (predecessor_id, successor_id)
        );
INSERT INTO "dependencies" VALUES(1,1,2,'FF',2,'workday','process','manual',NULL,NULL);
CREATE TABLE path_nodes (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            name TEXT NOT NULL UNIQUE,
            node_type TEXT NOT NULL DEFAULT 'junction',
            notes TEXT NOT NULL DEFAULT ''
        );
CREATE TABLE path_segment_calendar_exceptions (
            segment_id INTEGER NOT NULL,
            exception_date TEXT NOT NULL,
            is_available INTEGER NOT NULL CHECK (is_available IN (0, 1)),
            name TEXT NOT NULL DEFAULT '',
            PRIMARY KEY (segment_id, exception_date),
            FOREIGN KEY (segment_id) REFERENCES path_segments(id) ON DELETE CASCADE
        );
CREATE TABLE path_segments (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            name TEXT NOT NULL UNIQUE,
            from_node_id INTEGER NOT NULL,
            to_node_id INTEGER NOT NULL,
            direction TEXT NOT NULL DEFAULT 'two_way'
                CHECK (direction IN ('two_way', 'forward')),
            travel_minutes INTEGER NOT NULL DEFAULT 10 CHECK (travel_minutes >= 5),
            resource_id INTEGER NOT NULL UNIQUE,
            is_workface INTEGER NOT NULL DEFAULT 0,
            available_from TEXT,
            available_until TEXT,
            activation_event_id INTEGER,
            deactivation_event_id INTEGER,
            notes TEXT NOT NULL DEFAULT '',
            FOREIGN KEY (from_node_id) REFERENCES path_nodes(id),
            FOREIGN KEY (to_node_id) REFERENCES path_nodes(id),
            FOREIGN KEY (resource_id) REFERENCES resources(id) ON DELETE CASCADE,
            CHECK (from_node_id <> to_node_id)
        );
CREATE TABLE process_template_dependencies (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            predecessor_template_id INTEGER NOT NULL,
            successor_template_id INTEGER NOT NULL,
            relation_type TEXT NOT NULL CHECK (relation_type IN ('FS', 'SS', 'FF', 'SF')),
            lag_days INTEGER NOT NULL DEFAULT 0 CHECK (lag_days >= 0),
            lag_unit TEXT NOT NULL DEFAULT 'calendar_day' CHECK (lag_unit IN ('workday', 'calendar_day')),
            constraint_category TEXT NOT NULL DEFAULT 'process',
            FOREIGN KEY (predecessor_template_id) REFERENCES process_templates(id) ON DELETE CASCADE,
            FOREIGN KEY (successor_template_id) REFERENCES process_templates(id) ON DELETE CASCADE,
            CHECK (predecessor_template_id <> successor_template_id),
            UNIQUE (predecessor_template_id, successor_template_id)
        );
CREATE TABLE process_templates (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            name TEXT NOT NULL UNIQUE,
            default_trade TEXT NOT NULL DEFAULT '杂工',
            notes TEXT NOT NULL DEFAULT '',
            created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
            updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
        );
CREATE TABLE resources (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            name TEXT NOT NULL,
            resource_type TEXT NOT NULL CHECK (
                resource_type IN ('crew', 'workface', 'equipment', 'access', 'inspector')
            ),
            capacity REAL NOT NULL DEFAULT 1 CHECK (capacity > 0),
            enabled INTEGER NOT NULL DEFAULT 1 CHECK (enabled IN (0, 1)),
            notes TEXT NOT NULL DEFAULT '',
            created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
            updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
            UNIQUE(name, resource_type)
        );
CREATE TABLE route_template_steps (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            route_id INTEGER NOT NULL,
            segment_id INTEGER NOT NULL,
            sort_order INTEGER NOT NULL,
            reverse_travel INTEGER NOT NULL DEFAULT 0 CHECK (reverse_travel IN (0, 1)),
            duration_minutes INTEGER NOT NULL CHECK (duration_minutes >= 5),
            demand_amount REAL NOT NULL DEFAULT 1 CHECK (demand_amount > 0),
            FOREIGN KEY (route_id) REFERENCES route_templates(id) ON DELETE CASCADE,
            FOREIGN KEY (segment_id) REFERENCES path_segments(id),
            UNIQUE (route_id, sort_order)
        );
CREATE TABLE route_templates (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            name TEXT NOT NULL UNIQUE,
            default_trade TEXT NOT NULL DEFAULT '杂工',
            notes TEXT NOT NULL DEFAULT '',
            alternative_route_id INTEGER
        );
CREATE TABLE schedule_runs (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
            status_date TEXT,
            optimization_goal TEXT NOT NULL,
            name TEXT NOT NULL,
            is_current INTEGER NOT NULL DEFAULT 0 CHECK (is_current IN (0, 1))
        );
INSERT INTO "schedule_runs" VALUES(1,'2026-11-02 02:49:28',NULL,'stable','初次排程',1);
CREATE TABLE schedule_settings (
            id INTEGER PRIMARY KEY CHECK (id = 1),
            plan_name TEXT NOT NULL DEFAULT '工程进度计划',
            project_start TEXT NOT NULL,
            weekend_working INTEGER NOT NULL DEFAULT 0 CHECK (weekend_working IN (0, 1)),
            ignore_noise_restrictions INTEGER NOT NULL DEFAULT 0
                CHECK (ignore_noise_restrictions IN (0, 1)),
            work_sessions TEXT NOT NULL DEFAULT '08:00-12:00,13:00-17:00',
            required_finish TEXT,
            status_date TEXT,
            optimization_goal TEXT NOT NULL DEFAULT 'stable',
            overtime_lunch INTEGER NOT NULL DEFAULT 0,
            overtime_night INTEGER NOT NULL DEFAULT 0,
            overtime_holiday INTEGER NOT NULL DEFAULT 0,
            crew_max_daily_hours REAL NOT NULL DEFAULT 8,
            crew_max_consecutive_days INTEGER NOT NULL DEFAULT 0,
            resource_leveling_mode TEXT NOT NULL DEFAULT 'delay',
            auto_recalculate INTEGER NOT NULL DEFAULT 1
        );
INSERT INTO "schedule_settings" VALUES(1,'工程进度计划','2026-09-01',0,0,'08:00-12:00,13:00-17:00',NULL,NULL,'stable',0,0,0,8.0,0,'delay',1);
CREATE TABLE task_resource_demands (
            task_id INTEGER NOT NULL,
            resource_id INTEGER NOT NULL,
            demand_amount REAL NOT NULL DEFAULT 1 CHECK (demand_amount > 0),
            PRIMARY KEY (task_id, resource_id),
            FOREIGN KEY (task_id) REFERENCES tasks(id) ON DELETE CASCADE,
            FOREIGN KEY (resource_id) REFERENCES resources(id) ON DELETE CASCADE
        );
CREATE TABLE task_schedule_results (
            run_id INTEGER NOT NULL,
            task_id INTEGER NOT NULL,
            start TEXT,
            finish TEXT,
            crew_id INTEGER,
            total_float REAL,
            free_float REAL,
            reason_code TEXT NOT NULL DEFAULT '',
            PRIMARY KEY (run_id, task_id),
            FOREIGN KEY (run_id) REFERENCES schedule_runs(id) ON DELETE CASCADE,
            FOREIGN KEY (task_id) REFERENCES tasks(id) ON DELETE CASCADE,
            FOREIGN KEY (crew_id) REFERENCES resources(id) ON DELETE SET NULL
        );
INSERT INTO "task_schedule_results" VALUES(1,2,'2026-09-02T08:00','2026-09-02T12:00',NULL,NULL,NULL,'');
CREATE TABLE tasks (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            parent_id INTEGER,
            name TEXT NOT NULL,
            trade TEXT NOT NULL DEFAULT '杂工',
            duration INTEGER NOT NULL DEFAULT 1 CHECK (duration >= 1),
            duration_days REAL,
            duration_minutes INTEGER,
            task_type TEXT NOT NULL DEFAULT 'work',
            event_status TEXT NOT NULL DEFAULT 'derived',
            event_time TEXT,
            has_noise INTEGER NOT NULL DEFAULT 0 CHECK (has_noise IN (0, 1)),
            calendar_type TEXT NOT NULL DEFAULT 'working',
            priority INTEGER NOT NULL DEFAULT 50,
            constraint_start TEXT,
            sort_order INTEGER NOT NULL DEFAULT 0,
            notes TEXT NOT NULL DEFAULT '',
            created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
            updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
            process_template_id INTEGER,
            work_template_step_id INTEGER,
            template_instance_id INTEGER,
            route_template_id INTEGER,
            spatial_occupancy_mode TEXT NOT NULL DEFAULT 'reduce',
            traffic_reduction REAL NOT NULL DEFAULT 1,
            FOREIGN KEY (parent_id) REFERENCES tasks(id) ON DELETE CASCADE,
            FOREIGN KEY (process_template_id) REFERENCES process_templates(id) ON DELETE SET NULL,
            FOREIGN KEY (work_template_step_id) REFERENCES work_template_steps(id) ON DELETE SET NULL,
            FOREIGN KEY (template_instance_id) REFERENCES tasks(id) ON DELETE CASCADE
        );
INSERT INTO "tasks" VALUES(1,NULL,'基础 ''施工''; --','自定义工种',2,1.5,720,'work','derived',NULL,0,'working',50,'2026-09-02',10,'保留说明','2026-11-02 02:49:28','2026-11-02 02:49:28',NULL,NULL,NULL,NULL,'reduce',1.0);
INSERT INTO "tasks" VALUES(2,1,'后续任务','杂工',1,0.5,240,'work','derived',NULL,0,'working',50,'2026-09-02',20,'','2026-11-02 02:49:28','2026-11-02 02:49:28',NULL,NULL,NULL,NULL,'reduce',1.0);
CREATE TABLE trade_definitions (
            name TEXT PRIMARY KEY,
            color TEXT NOT NULL,
            sort_order INTEGER NOT NULL DEFAULT 0
        );
INSERT INTO "trade_definitions" VALUES('杂工','#78909C',0);
INSERT INTO "trade_definitions" VALUES('泥瓦工','#C97838',1);
INSERT INTO "trade_definitions" VALUES('水电工','#1976D2',2);
INSERT INTO "trade_definitions" VALUES('木工','#8D6E63',3);
INSERT INTO "trade_definitions" VALUES('油漆工','#8E5AA9',4);
INSERT INTO "trade_definitions" VALUES('安装工','#2E8B57',5);
CREATE TABLE work_template_step_dependencies (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            template_id INTEGER NOT NULL,
            predecessor_step_id INTEGER NOT NULL,
            successor_step_id INTEGER NOT NULL,
            relation_type TEXT NOT NULL CHECK (relation_type IN ('FS', 'SS', 'FF', 'SF')),
            lag_days INTEGER NOT NULL DEFAULT 0 CHECK (lag_days >= 0),
            lag_unit TEXT NOT NULL DEFAULT 'calendar_day' CHECK (lag_unit IN ('workday', 'calendar_day')),
            constraint_category TEXT NOT NULL DEFAULT 'process',
            FOREIGN KEY (template_id) REFERENCES process_templates(id) ON DELETE CASCADE,
            FOREIGN KEY (predecessor_step_id) REFERENCES work_template_steps(id) ON DELETE CASCADE,
            FOREIGN KEY (successor_step_id) REFERENCES work_template_steps(id) ON DELETE CASCADE,
            CHECK (predecessor_step_id <> successor_step_id),
            UNIQUE (predecessor_step_id, successor_step_id)
        );
CREATE TABLE work_template_steps (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            template_id INTEGER NOT NULL,
            name TEXT NOT NULL,
            task_type TEXT NOT NULL DEFAULT 'work',
            role TEXT NOT NULL DEFAULT 'execution',
            default_trade TEXT NOT NULL DEFAULT '杂工',
            duration_minutes INTEGER NOT NULL DEFAULT 480 CHECK (duration_minutes >= 0),
            calendar_type TEXT NOT NULL DEFAULT 'working',
            has_noise INTEGER NOT NULL DEFAULT 0 CHECK (has_noise IN (0, 1)),
            event_status TEXT NOT NULL DEFAULT 'derived',
            sort_order INTEGER NOT NULL DEFAULT 0,
            notes TEXT NOT NULL DEFAULT '',
            FOREIGN KEY (template_id) REFERENCES process_templates(id) ON DELETE CASCADE
        );
CREATE INDEX idx_tasks_parent ON tasks(parent_id);
CREATE INDEX idx_dependencies_successor ON dependencies(successor_id);
CREATE INDEX idx_task_resources_resource
            ON task_resource_demands(resource_id);
CREATE INDEX idx_task_schedule_results_task
            ON task_schedule_results(task_id);
CREATE UNIQUE INDEX idx_schedule_runs_current
            ON schedule_runs(is_current) WHERE is_current = 1;
CREATE INDEX idx_tasks_process_template ON tasks(process_template_id);
DELETE FROM "sqlite_sequence";
INSERT INTO "sqlite_sequence" VALUES('tasks',2);
INSERT INTO "sqlite_sequence" VALUES('dependencies',1);
INSERT INTO "sqlite_sequence" VALUES('schedule_runs',1);