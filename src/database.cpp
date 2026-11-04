#include "planforge/database.h"
#include "interval_storage.h"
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
        if(!columns(s,"task_schedule_results").contains("productive_intervals"))s.execute("ALTER TABLE task_schedule_results ADD COLUMN productive_intervals TEXT");
        s.execute("CREATE INDEX IF NOT EXISTS idx_tasks_process_template ON tasks(process_template_id)");
        s.execute("UPDATE tasks SET duration_days = duration WHERE duration_days IS NULL");
        s.execute("UPDATE tasks SET duration_minutes = CAST(ROUND(duration_days * 480) AS INTEGER) WHERE duration_minutes IS NULL");
        s.execute("INSERT OR IGNORE INTO schedule_settings(id, project_start) VALUES(1, ?)", {QDate::currentDate().toString(Qt::ISODate)});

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
        s.execute(QString::fromUtf8(legacyCleanupSql));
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
int Database::saveSchedule(const QMap<int, StoredScheduleResult> &results, QString name, QString statusDate, QString optimizationGoal) {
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
        for (auto it=results.cbegin(); it!=results.cend(); ++it) {
            const auto &r = it.value();
            s.execute("INSERT INTO task_schedule_results(run_id, task_id, start, finish, crew_id, total_float, free_float, reason_code, productive_intervals) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?)",
                {runId, it.key(), r.dates ? QVariant(timestamp(r.dates->start)) : QVariant(QMetaType::fromType<QString>()),
                 r.dates ? QVariant(timestamp(r.dates->finish)) : QVariant(QMetaType::fromType<QString>()),
                 r.crewId ? QVariant(*r.crewId) : nullInteger(), optionalNumber(r.totalFloat), optionalNumber(r.freeFloat), r.reason.isNull() ? QStringLiteral("") : r.reason,detail::encodeIntervals(r.productiveIntervals)});
        }
    });
    return runId;
}
}
