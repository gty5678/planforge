#include "planforge/database.h"
#include "interval_storage.h"
#include <QSet>
#include <cmath>
#include <stdexcept>

namespace {
using namespace pf;
void validate(Resource &r) {
    token(r.type);r.name=r.name.trimmed();r.notes=r.notes.trimmed();
    if (r.name.isEmpty()) throw std::invalid_argument("资源名称不能为空");
    if (!std::isfinite(r.capacity) || r.capacity<=0) throw std::invalid_argument("资源容量必须大于零");
    if (r.type==ResourceType::Resource) throw std::invalid_argument("请选择具体施工资源类型");
}
void skills(DatabaseSession &s,int id,const Resource &r) {
    s.execute("DELETE FROM crew_skills WHERE resource_id=?",{id});
    if (r.type!=ResourceType::Crew) return;
    QSet<QString> unique;
    for (auto skill:r.skills) {
        skill=skill.trimmed();
        if (s.rows("SELECT 1 FROM trade_definitions WHERE name=?",{skill}).isEmpty()) throw std::invalid_argument("未知工种能力");
        unique.insert(skill);
    }
    for (const auto &skill:unique) s.execute("INSERT INTO crew_skills(resource_id,trade) VALUES(?,?)",{id,skill});
}
}
namespace pf {
QVector<Resource> Database::resources(std::optional<ResourceType> type) const {
    QVector<Resource> result;
    session([&](DatabaseSession &s){
        auto rows=s.rows("SELECT r.*, ps.id AS path_segment_id, ps.is_workface, ps.available_from, ps.available_until, ps.activation_event_id, ps.deactivation_event_id FROM resources r LEFT JOIN path_segments ps ON ps.resource_id=r.id ORDER BY r.resource_type,r.name,r.id");
        QMap<int,qsizetype> index;
        for (const auto &row:rows) {
            Resource r;r.id=row["id"].toInt();r.name=row["name"].toString();r.type=resourceType(row["resource_type"].toString());
            if (type && r.type!=*type) continue;
            r.capacity=row["capacity"].toDouble();r.enabled=row["enabled"].toBool();r.notes=row["notes"].toString();r.isWorkface=row["is_workface"].toBool();
            if (!row["path_segment_id"].isNull()) r.pathSegmentId=row["path_segment_id"].toInt();
            if (!row["activation_event_id"].isNull()) r.activationEventId=row["activation_event_id"].toInt();
            if (!row["deactivation_event_id"].isNull()) r.deactivationEventId=row["deactivation_event_id"].toInt();
            r.availableFrom=QDate::fromString(row["available_from"].toString(),Qt::ISODate);r.availableUntil=QDate::fromString(row["available_until"].toString(),Qt::ISODate);
            index[r.id]=result.size();result.append(r);
        }
        for (const auto &row:s.rows("SELECT resource_id,trade FROM crew_skills ORDER BY resource_id,trade")) if (index.contains(row["resource_id"].toInt())) result[index[row["resource_id"].toInt()]].skills.append(row["trade"].toString());
        auto calendarRows=s.rows("SELECT resource_id,exception_date,is_working AS available FROM crew_calendar_exceptions UNION ALL SELECT ps.resource_id,pc.exception_date,pc.is_available AS available FROM path_segment_calendar_exceptions pc JOIN path_segments ps ON ps.id=pc.segment_id");
        for (const auto &row:calendarRows) if (index.contains(row["resource_id"].toInt())) result[index[row["resource_id"].toInt()]].availabilityExceptions[QDate::fromString(row["exception_date"].toString(),Qt::ISODate)]=row["available"].toBool();
    }); return result;
}
QVector<Resource> Database::spatialObjects() const {
    QVector<Resource> result;for(const auto &resource:resources())if(resource.type==ResourceType::Workface || resource.type==ResourceType::Access)result.append(resource);return result;
}
QVector<Resource> Database::operationalResources() const {
    QVector<Resource> result;for(const auto &resource:resources())if(resource.type==ResourceType::Crew || resource.type==ResourceType::Equipment || resource.type==ResourceType::Inspector)result.append(resource);return result;
}
int Database::addResource(Resource resource) {
    validate(resource);int id=0;
    session([&](DatabaseSession &s){
        id=s.execute("INSERT INTO resources(name,resource_type,capacity,enabled,notes) VALUES(?,?,?,?,?)",{resource.name,token(resource.type),resource.capacity,int(resource.enabled),resource.notes.isNull()?QStringLiteral(""):resource.notes}).lastInsertId().toInt();
        skills(s,id,resource);
    });return id;
}
void Database::updateResource(int id,Resource resource,bool replaceSkills) {
    validate(resource);
    session([&](DatabaseSession &s){
        s.execute("UPDATE resources SET name=?,resource_type=?,capacity=?,enabled=?,notes=?,updated_at=CURRENT_TIMESTAMP WHERE id=?",{resource.name,token(resource.type),resource.capacity,int(resource.enabled),resource.notes.isNull()?QStringLiteral(""):resource.notes,id});
        if (resource.type!=ResourceType::Crew) {
            skills(s,id,resource);s.execute("DELETE FROM crew_calendar_exceptions WHERE resource_id=?",{id});
        } else if (replaceSkills) {
            skills(s,id,resource);
            if (!s.rows("SELECT 1 FROM task_resource_demands WHERE resource_id=?",{id}).isEmpty()) throw std::invalid_argument("班组不能作为任务占用资源手动指定");
        }
    });
}
void Database::deleteResource(int id) {
    session([&](DatabaseSession &s){s.execute("UPDATE task_schedule_results SET crew_id=NULL WHERE crew_id=?",{id});s.execute("DELETE FROM resources WHERE id=?",{id});});
}
void Database::saveCrewCalendarExceptions(int id,const QVector<QDate> &dates,bool working,const QString &name) {
    if (dates.isEmpty()) return;
    session([&](DatabaseSession &s){
        auto rows=s.rows("SELECT resource_type FROM resources WHERE id=?",{id});
        if (rows.isEmpty() || rows.first()["resource_type"].toString()!="crew") throw std::invalid_argument("只有班组可以设置上班日历");
        for (auto date:dates) {
            if (!date.isValid()) throw std::invalid_argument("无效班组日历日期");
            s.execute("INSERT INTO crew_calendar_exceptions(resource_id,exception_date,is_working,name) VALUES(?,?,?,?) ON CONFLICT(resource_id,exception_date) DO UPDATE SET is_working=excluded.is_working,name=excluded.name",
                {id,date.toString(Qt::ISODate),int(working),name.isNull()?QStringLiteral(""):name.trimmed()});
        }
    });
}
void Database::deleteCrewCalendarExceptions(int id,const QVector<QDate> &dates) {
    session([&](DatabaseSession &s){for (auto date:dates)s.execute("DELETE FROM crew_calendar_exceptions WHERE resource_id=? AND exception_date=?",{id,date.toString(Qt::ISODate)});});
}
QMap<int,StoredScheduleResult> Database::scheduleResults(std::optional<int> runId) const {
    QMap<int,StoredScheduleResult> result;
    session([&](DatabaseSession &s){
        auto runs=runId?s.rows("SELECT id FROM schedule_runs WHERE id=?",{*runId}):s.rows("SELECT id FROM schedule_runs WHERE is_current=1");
        if (runs.isEmpty()) {if(runId)throw std::invalid_argument("排程版本不存在");return;}
        for (const auto &row:s.rows("SELECT * FROM task_schedule_results WHERE run_id=?",{runs.first()["id"]})) {
            StoredScheduleResult r;
            auto start=QDateTime::fromString(row["start"].toString(),Qt::ISODate),finish=QDateTime::fromString(row["finish"].toString(),Qt::ISODate);
            if (start.isValid() && finish.isValid()) r.dates=Span{civil(start.date(),start.time()),civil(finish.date(),finish.time())};
            if (!row["crew_id"].isNull())r.crewId=row["crew_id"].toInt();
            if (!row["total_float"].isNull())r.totalFloat=row["total_float"].toDouble();
            if (!row["free_float"].isNull())r.freeFloat=row["free_float"].toDouble();
            r.reason=row["reason_code"].toString();r.productiveIntervals=detail::decodeIntervals(row["productive_intervals"]);result[row["task_id"].toInt()]=r;
        }
    });return result;
}
}
