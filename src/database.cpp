#include "planforge/database.h"
#include "interval_storage.h"
#include "planforge/result_codec.h"
#include <QCryptographicHash>
#include <QDataStream>
#include "workface_binding.h"
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QSqlError>
#include <QSqlRecord>
#include <QUuid>
#include <stdexcept>

#include "schema.inc"

namespace {
[[noreturn]] void sqlError(const QSqlError &error) {
    throw std::runtime_error(error.text().toUtf8().constData());
}
QSet<QString> columns(pf::DatabaseSession &s, const QString &table) {
    // table names originate only from compiled migration constants.
    QSet<QString> result;
    for (const auto &row : s.rows("PRAGMA table_info(" + table + ")")) result.insert(row["name"].toString());
    return result;
}
QVariant nullInteger() { return QVariant(QMetaType::fromType<int>()); }
QVariant optionalNumber(const std::optional<double> &value) {
    return value ? QVariant(*value) : QVariant(QMetaType::fromType<double>());
}
QString timestamp(QDateTime time) {
    return time.toString(time.time().msec()?"yyyy-MM-dd'T'HH:mm:ss.zzz":time.time().second()?"yyyy-MM-dd'T'HH:mm:ss":"yyyy-MM-dd'T'HH:mm");
}
}
namespace pf {
DatabaseSession::DatabaseSession(const QString &path) : name_(QUuid::createUuid().toString()) {
    connection_ = QSqlDatabase::addDatabase("QSQLITE", name_);
    connection_.setDatabaseName(path);
    if (!connection_.open()) {
        auto error = connection_.lastError();
        connection_ = {};
        QSqlDatabase::removeDatabase(name_);
        sqlError(error);
    }
    try {
        execute("PRAGMA foreign_keys = ON");
        execute("PRAGMA busy_timeout = 5000");
        if (!connection_.transaction()) sqlError(connection_.lastError());
    } catch (...) {
        connection_.close(); connection_ = {};
        QSqlDatabase::removeDatabase(name_);
        throw;
    }
}
DatabaseSession::~DatabaseSession() {
    if (!committed_) connection_.rollback();
    connection_.close(); connection_ = {};
    QSqlDatabase::removeDatabase(name_);
}
QSqlQuery DatabaseSession::execute(const QString &sql, const QVariantList &parameters) {
    QSqlQuery query(connection_);
    if (!query.prepare(sql)) sqlError(query.lastError());
    for (const auto &value : parameters) query.addBindValue(value);
    if (!query.exec()) sqlError(query.lastError());
    return query;
}
Rows DatabaseSession::rows(const QString &sql, const QVariantList &parameters) {
    auto query = execute(sql, parameters);
    Rows result;
    const auto record = query.record();
    while (query.next()) {
        QVariantMap row;
        for (int i = 0; i < record.count(); ++i) row.insert(record.fieldName(i), query.value(i));
        result.append(row);
    }
    return result;
}
void DatabaseSession::commit() {
    if (!connection_.commit()) sqlError(connection_.lastError());
    committed_ = true;
}
Database::Database(QString path) : path_(QFileInfo(path).absoluteFilePath()) {
    if (!QDir().mkpath(QFileInfo(path_).absolutePath())) throw std::runtime_error("无法创建数据库目录");
    initialize();
}
void Database::session(const std::function<void(DatabaseSession &)> &operation) const {
    DatabaseSession s(path_);
    operation(s);
    s.commit();
}
void Database::initialize() {
    session([](DatabaseSession &s) {
        for (const auto &statement : QString::fromUtf8(schemaSql).split(';', Qt::SkipEmptyParts))
            if (!statement.trimmed().isEmpty()) s.execute(statement);
        const auto originalTaskColumns = columns(s, "tasks");
        const QRegularExpression additive("^ALTER TABLE (\\w+) ADD COLUMN (\\w+) ");
        for (const auto *migration : columnMigrations) {
            const auto sql = QString::fromUtf8(migration);
            const auto match = additive.match(sql);
            if (!match.hasMatch()) throw std::logic_error("无效的编译期迁移 SQL");
            if (!columns(s, match.captured(1)).contains(match.captured(2))) s.execute(sql);
        }
        // Native C++ output extension; NULL means an older run has no exact ledger.
        if(!columns(s,"actual_occupancy").contains("demand"))
            s.execute("ALTER TABLE actual_occupancy ADD COLUMN demand REAL NOT NULL DEFAULT 1 CHECK(demand>0)");
        if(!columns(s,"schedule_audit").contains("result_v1"))
            s.execute("ALTER TABLE schedule_audit ADD COLUMN result_v1 BLOB");
        if(!columns(s,"task_schedule_results").contains("execution_status"))s.execute("ALTER TABLE task_schedule_results ADD COLUMN execution_status INTEGER");
        if(!columns(s,"task_schedule_results").contains("forecast_minutes"))s.execute("ALTER TABLE task_schedule_results ADD COLUMN forecast_minutes INTEGER");
        if(!columns(s,"task_resource_demands").contains("occupancy")){
            s.execute("ALTER TABLE task_resource_demands ADD COLUMN occupancy INTEGER NOT NULL DEFAULT 0 CHECK(occupancy BETWEEN 0 AND 4)");
            s.execute("UPDATE task_resource_demands SET occupancy=1 WHERE resource_id IN (SELECT resource_id FROM crew_calendar_exceptions WHERE daily_capacity IS NOT NULL)");
        }
        if(!columns(s,"task_resource_demands").contains("phase_minutes"))s.execute("ALTER TABLE task_resource_demands ADD COLUMN phase_minutes INTEGER NOT NULL DEFAULT 0");
        if(!columns(s,"task_resource_demands").contains("release_event_id"))s.execute("ALTER TABLE task_resource_demands ADD COLUMN release_event_id INTEGER REFERENCES tasks(id) ON DELETE RESTRICT");
        if(!originalTaskColumns.contains("crew_occupancy")){
            s.execute("ALTER TABLE tasks ADD COLUMN crew_occupancy INTEGER NOT NULL DEFAULT 1 CHECK(crew_occupancy IN (0,1))");
            s.execute("UPDATE tasks SET crew_occupancy=0 WHERE id NOT IN (SELECT task_id FROM task_schedule_results WHERE crew_id IN (SELECT resource_id FROM crew_calendar_exceptions WHERE daily_capacity IS NOT NULL))");
        }
        if(!columns(s,"task_schedule_results").contains("productive_intervals"))s.execute("ALTER TABLE task_schedule_results ADD COLUMN productive_intervals TEXT");
        s.execute("CREATE INDEX IF NOT EXISTS idx_tasks_process_template ON tasks(process_template_id)");
        s.execute("UPDATE tasks SET duration_days = duration WHERE duration_days IS NULL");
        s.execute("UPDATE tasks SET duration_minutes = CAST(ROUND(duration_days * 480) AS INTEGER) WHERE duration_minutes IS NULL");
        s.execute("INSERT OR IGNORE INTO schedule_settings(id, project_start) VALUES(1, ?)", {QDate::currentDate().toString(Qt::ISODate)});

        s.execute(QString::fromUtf8(legacyCleanupSql));
        // Older splits saved the bound workface as a prefix in the task name.
        for (const auto &row:s.rows(QStringLiteral(
            "SELECT t.id,t.name,p.name AS parent_name,w.name AS workface_name "
            "FROM tasks t JOIN tasks p ON p.id=t.parent_id "
            "JOIN task_resource_demands d ON d.task_id=t.id JOIN (%1) w ON w.id=d.resource_id "
            "WHERE substr(t.name,1,length(w.name)+3)=w.name || ' · '")
            .arg(QString::fromLatin1(workfaceResourcesSql)))) {
            const auto name=row["name"].toString().mid(row["workface_name"].toString().size()+3);
            if (cleanTaskName(name)==cleanTaskName(row["parent_name"].toString()))
                s.execute("UPDATE tasks SET name=? WHERE id=?",{cleanTaskName(name),row["id"]});
        }
        for (const auto &row:s.rows("SELECT id,name FROM tasks WHERE name GLOB '*[（(]*'")) {
            const auto name=row["name"].toString();
            const auto cleaned=cleanTaskName(name);
            if (cleaned!=name) s.execute("UPDATE tasks SET name=? WHERE id=?",{cleaned,row["id"]});
        }

        const QStringList legacy{"calculated_start", "calculated_finish", "calculated_crew_id", "schedule_reason"};
        QStringList present, predicates;
        for (const auto &column : legacy) if (originalTaskColumns.contains(column)) {
            present.append(column);
            predicates.append(column + (column == "schedule_reason" ? " <> ''" : " IS NOT NULL"));
        }
        if (!present.isEmpty()) {
            const auto where = predicates.join(" OR ");
            if (!s.rows("SELECT 1 FROM tasks WHERE " + where + " LIMIT 1").isEmpty()) {
                // Preserve legacy results even when versioned history already exists.
                // A published current version remains current; the import is archived.
                const bool makeCurrent=s.rows("SELECT 1 FROM schedule_runs WHERE is_current=1 LIMIT 1").isEmpty();
                s.execute("INSERT INTO schedule_runs(status_date, optimization_goal, name, is_current) SELECT status_date, optimization_goal, ?, ? FROM schedule_settings WHERE id = 1",
                    {makeCurrent?QStringLiteral("迁移前当前计划"):QStringLiteral("迁移前旧版结果"),int(makeCurrent)});
                const auto runId = s.rows("SELECT last_insert_rowid() AS id").first()["id"];
                auto expression = [&](const QString &column, const QString &fallback) {
                    return present.contains(column) ? column : fallback;
                };
                s.execute("INSERT INTO task_schedule_results(run_id, task_id, start, finish, crew_id, reason_code) SELECT ?, id, "
                    + expression("calculated_start", "NULL") + ", " + expression("calculated_finish", "NULL")
                    + ", " + expression("calculated_crew_id", "NULL") + ", " + expression("schedule_reason", "''")
                    + " FROM tasks WHERE " + where, {runId});
            }
        }
        for (const auto &column : present) s.execute("ALTER TABLE tasks DROP COLUMN " + column);

        // Keep the legacy column for compatibility with projects created by earlier releases.
        bool convertedRelations = false;
        for (const auto &table : {QStringLiteral("dependencies"),
                                  QStringLiteral("process_template_dependencies"),
                                  QStringLiteral("work_template_step_dependencies")}) {
            auto update = s.execute("UPDATE " + table + " SET relation_type = 'FS' WHERE relation_type IS NOT 'FS'");
            convertedRelations |= update.numRowsAffected() > 0;
            // Existing tables can still have the old CHECK constraint.
            s.execute(QStringLiteral("CREATE TRIGGER IF NOT EXISTS %1_fs_insert BEFORE INSERT ON %1 "
                                     "WHEN NEW.relation_type IS NOT 'FS' "
                                     "BEGIN SELECT RAISE(ABORT, 'Only FS dependencies are supported'); END").arg(table));
            s.execute(QStringLiteral("CREATE TRIGGER IF NOT EXISTS %1_fs_update BEFORE UPDATE OF relation_type ON %1 "
                                     "WHEN NEW.relation_type IS NOT 'FS' "
                                     "BEGIN SELECT RAISE(ABORT, 'Only FS dependencies are supported'); END").arg(table));
        }
        if (convertedRelations)
            s.execute("UPDATE schedule_runs SET is_current = 0 WHERE is_current = 1");

        const QStringList trades{"杂工","泥瓦工","水电工","木工","油漆工","安装工"};
        const QStringList colors{"#78909C","#C97838","#1976D2","#8D6E63","#8E5AA9","#2E8B57"};
        if (s.rows("SELECT 1 FROM trade_definitions LIMIT 1").isEmpty())
            for (int i=0; i<trades.size(); ++i)
                s.execute("INSERT INTO trade_definitions(name, color, sort_order) VALUES(?, ?, ?)", {trades[i], colors[i], i});
        auto existing = s.rows("SELECT trade AS name FROM tasks UNION SELECT default_trade FROM process_templates UNION SELECT default_trade FROM work_template_steps UNION SELECT trade FROM crew_skills UNION SELECT default_trade FROM route_templates");
        int order = s.rows("SELECT COALESCE(MAX(sort_order), -1) + 1 AS next FROM trade_definitions").first()["next"].toInt();
        for (const auto &row : existing) {
            auto name = row["name"].toString().trimmed();
            if (name.isEmpty()) name = trades.first();
            auto query = s.execute("INSERT OR IGNORE INTO trade_definitions(name, color, sort_order) VALUES(?, '#607D8B', ?)", {name, order});
            if (query.numRowsAffected()) ++order;
        }
        s.execute("DELETE FROM task_resource_demands WHERE resource_id IN (SELECT id FROM resources WHERE resource_type = 'crew')");
    });
}
QMap<QString,int> Database::viewExpansionDepths() const {
    QMap<QString,int> depths;
    session([&](DatabaseSession &s) {
        for (const auto &row : s.rows("SELECT view_name, visible_levels FROM view_expansion"))
            depths.insert(row["view_name"].toString(), row["visible_levels"].toInt());
    });
    return depths;
}
void Database::setViewExpansionDepth(const QString &view, int visibleLevels) {
    session([&](DatabaseSession &s) {
        s.execute("INSERT INTO view_expansion(view_name, visible_levels) VALUES(?, ?) "
                  "ON CONFLICT(view_name) DO UPDATE SET visible_levels = excluded.visible_levels",
                  {view, visibleLevels});
    });
}
QVariantMap Database::settings() const {
    QVariantMap result;
    session([&](DatabaseSession &s) { result = s.rows("SELECT * FROM schedule_settings WHERE id = 1").first(); });
    return result;
}
Rows Database::scheduleRuns() const {
    Rows result;
    session([&](DatabaseSession &s) { result = s.rows("SELECT sr.*, COUNT(tsr.task_id) AS result_count FROM schedule_runs sr LEFT JOIN task_schedule_results tsr ON tsr.run_id = sr.id GROUP BY sr.id ORDER BY sr.created_at DESC, sr.id DESC"); });
    return result;
}
std::optional<int> Database::currentScheduleRunId() const {
    std::optional<int> result;
    session([&](DatabaseSession &s) {
        auto rows = s.rows("SELECT id FROM schedule_runs WHERE is_current = 1");
        if (!rows.isEmpty()) result = rows.first()["id"].toInt();
    });
    return result;
}
void Database::setCurrentScheduleRun(int id) {
    session([id](DatabaseSession &s) {
        if (s.rows("SELECT 1 FROM schedule_runs WHERE id = ?", {id}).isEmpty()) throw std::invalid_argument("排程版本不存在");
        s.execute("UPDATE schedule_runs SET is_current = 0 WHERE is_current = 1");
        s.execute("UPDATE schedule_runs SET is_current = 1 WHERE id = ?", {id});
    });
}
QByteArray Database::inputDigest(const ProjectSettings &p) const {
    // Hash only editable inputs. Publishing changes the current run and hence
    // the next solve's baseline, but does not itself edit the project.
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer;
    QDataStream out(&buffer,QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_6_0);
    out<<p.projectStart<<p.statusDate<<p.weekendWorking<<p.ignoreNoiseRestrictions<<p.workSessions
       <<p.requiredFinish<<p.optimizationGoal<<p.overtimeLunch<<p.overtimeNight<<p.overtimeHoliday
       <<p.crewMaxDailyHours<<p.crewMaxConsecutiveDays<<p.resourceLevelingMode;
    session([&](DatabaseSession &s){
        for(QString table:{"tasks","dependencies","resources","task_resource_demands","task_production",
            "activity_execution","actual_occupancy","crew_skills","crew_calendar_exceptions","calendar_exceptions",
            "materials","stock_entries","space_rules","path_nodes","path_segments","path_segment_calendar_exceptions",
            "process_templates","process_template_dependencies","work_template_steps","work_template_step_dependencies"}){
            out<<table<<s.rows("SELECT * FROM "+table+" ORDER BY rowid");
        }
    });
    hash.addData(buffer);
    return hash.result();
}
ScheduleResult Database::loadSchedule(std::optional<int> requested) const {
    auto run=requested?requested:currentScheduleRunId();
    ScheduleResult result;
    result.status=ScheduleStatus::Invalid;
    result.termination="no_saved_run";
    if(!run)return result;
    Rows audit;
    session([&](DatabaseSession &s){
        audit=s.rows("SELECT * FROM schedule_audit WHERE run_id=?",{*run});
    });
    if(!audit.isEmpty() && !audit.first()["result_v1"].isNull()){
        result=decodeSchedule(audit.first()["result_v1"].toByteArray());
        result.stale=result.inputDigest.isEmpty() || result.inputDigest!=inputDigest(projectSettings());
        return result;
    }
    // No joins to today's tasks or facts. A missing status is non-publishable.
    result.legacy=true;
    result.termination="legacy_unknown";
    if(!audit.isEmpty()){
        result.siteTimeline=audit.first()["timeline"].toString().split('\n',Qt::SkipEmptyParts);
        int code=audit.first()["status"].toInt();
        if(code>=0 && code<=int(ScheduleStatus::Cancelled))result.status=ScheduleStatus(code);
    }
    const auto rows=scheduleResults(*run);
    for(auto [id,row]:rows.asKeyValueRange()){
        if(row.dates){
            result.dates[id]=*row.dates;
            result.objectives.subsetFinish=std::max(result.objectives.subsetFinish,row.dates->finish);
            if(row.forecastMinutes)result.forecast[id]=*row.dates;
        }
        if(row.forecastMinutes)result.remainingMinutes[id]=*row.forecastMinutes;
        if(row.executionStatus)result.actuals[id].status=*row.executionStatus;
        if(row.crewId)result.crewAssignments[id]=*row.crewId;
        if(row.productiveIntervals)result.productiveIntervals[id]=*row.productiveIntervals;
        if(!row.occupancy.isEmpty())result.occupancy[id]=row.occupancy;
        result.reasons[id]=row.reason;
    }
    return result;
}
int Database::saveSchedule(const QMap<int, StoredScheduleResult> &results, QString name, QString statusDate, QString optimizationGoal,const ScheduleResult *audit) {
    if (name.isNull()) name = "排程 " + QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
    name = name.trimmed();
    if (name.isEmpty()) throw std::invalid_argument("排程版本名称不能为空");
    int runId = 0;
    session([&](DatabaseSession &s) {
        auto settings = s.rows("SELECT status_date, optimization_goal FROM schedule_settings WHERE id = 1").first();
        s.execute("UPDATE schedule_runs SET is_current = 0 WHERE is_current = 1");
        auto query = s.execute("INSERT INTO schedule_runs(status_date, optimization_goal, name, is_current) VALUES(?, ?, ?, 1)",
            {statusDate.isNull() ? settings["status_date"] : statusDate,
             optimizationGoal.isNull() ? settings["optimization_goal"] : optimizationGoal, name});
        runId = query.lastInsertId().toInt();
        if(audit){
            if(!audit->publishable())throw std::invalid_argument("不可发布诊断或无效排程");
            s.execute("INSERT INTO schedule_audit(run_id,status,timeline,result_v1) VALUES(?,?,?,?)",{runId,int(audit->status),QStringLiteral("")+audit->siteTimeline.join('\n'),encodeSchedule(*audit)});
            for(auto task=audit->occupancy.cbegin();task!=audit->occupancy.cend();++task)
                for(auto resource=task->cbegin();resource!=task->cend();++resource)
                    s.execute("INSERT INTO schedule_occupancy VALUES(?,?,?,?)",{runId,task.key(),resource.key(),detail::encodeIntervals(resource.value())});
        }
        for (auto it=results.cbegin(); it!=results.cend(); ++it) {
            const auto &r = it.value();
            s.execute("INSERT INTO task_schedule_results(run_id, task_id, start, finish, crew_id, total_float, free_float, reason_code, productive_intervals,execution_status,forecast_minutes) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                {runId, it.key(), r.dates ? QVariant(timestamp(r.dates->start)) : QVariant(QMetaType::fromType<QString>()),
                 r.dates ? QVariant(timestamp(r.dates->finish)) : QVariant(QMetaType::fromType<QString>()),
                 r.crewId ? QVariant(*r.crewId) : nullInteger(), optionalNumber(r.totalFloat), optionalNumber(r.freeFloat), r.reason.isNull() ? QStringLiteral("") : r.reason,detail::encodeIntervals(r.productiveIntervals),
                 r.executionStatus?QVariant(int(*r.executionStatus)):nullInteger(),r.forecastMinutes?QVariant(*r.forecastMinutes):nullInteger()});
        }
    });
    return runId;
}
}
