#include "planforge/database.h"
#include <QSet>
#include <algorithm>
#include <stdexcept>

namespace pf {
std::optional<Activity> Database::task(int id) const {
    for(auto task:tasks())if(task.id==id){
        session([&](DatabaseSession &s){auto rows=s.rows("SELECT SUM(duration_minutes) AS minutes FROM tasks WHERE parent_id=?",{id});if(!rows.first()["minutes"].isNull())task.durationMinutes=rows.first()["minutes"].toInt();});
        return task;
    }
    return std::nullopt;
}
QVector<Activity> Database::leafTasks() const {
    auto all=tasks();QSet<int> parents;for(const auto &t:all)if(t.parentId)parents.insert(*t.parentId);
    QVector<Activity> result;for(const auto &t:all)if(!parents.contains(t.id))result.append(t);return result;
}
QVector<Activity> Database::directChildren(int id) const {QVector<Activity> result;for(const auto &t:tasks())if(t.parentId==id)result.append(t);return result;}
QVector<Activity> Database::flowSummaries() const {
    auto all=tasks();QMap<int,int> counts;QSet<int> parents;
    for(const auto &t:all)if(t.parentId){++counts[*t.parentId];parents.insert(*t.parentId);}
    QVector<Activity> result;
    for(const auto &t:all)if(counts.value(t.id)>=2){bool nested=false;for(const auto &child:all)if(child.parentId==t.id && parents.contains(child.id))nested=true;if(!nested)result.append(t);}
    return result;
}
QVector<int> Database::flowDependencyIds(int id) const {
    QVector<int> result;session([&](DatabaseSession &s){
        auto rows=s.rows("SELECT p.parent_id AS predecessor_parent_id,s.parent_id AS successor_parent_id FROM dependencies d JOIN tasks p ON p.id=d.predecessor_id JOIN tasks s ON s.id=d.successor_id WHERE d.id=?",{id});
        if(rows.isEmpty() || rows.first()["predecessor_parent_id"].isNull() || rows.first()["successor_parent_id"].isNull() || rows.first()["predecessor_parent_id"]==rows.first()["successor_parent_id"])throw std::invalid_argument("请选择两道分段工序之间的一条流水关系");
        for(const auto &row:s.rows("SELECT d.id FROM dependencies d JOIN tasks p ON p.id=d.predecessor_id JOIN tasks s ON s.id=d.successor_id WHERE p.parent_id=? AND s.parent_id=? ORDER BY d.id",{rows.first()["predecessor_parent_id"],rows.first()["successor_parent_id"]}))result.append(row["id"].toInt());
    });return result;
}
QVector<CalendarException> Database::crewCalendarExceptions(int id) const {
    QVector<CalendarException> result;session([&](DatabaseSession &s){for(const auto &r:s.rows("SELECT * FROM crew_calendar_exceptions WHERE resource_id=? ORDER BY exception_date",{id}))result.append({QDate::fromString(r["exception_date"].toString(),Qt::ISODate),r["is_working"].toBool(),r["name"].toString()});});return result;
}
QVector<ConstraintRow> Database::constraintOverview() const {
    auto all=tasks();QMap<int,QString> names;QSet<int> parents;
    for(const auto &t:all){names[t.id]=t.name;if(t.parentId)parents.insert(*t.parentId);}
    QVector<ConstraintRow> rows;
    for(const auto &d:dependencies()) rows.append({"temporal",d.category,names[d.successor],names[d.predecessor]+QStringLiteral(" → ")+token(d.type)+" + "+QString::number(d.lagDays)+" "+(d.calendar==LagCalendar::CalendarDay?QStringLiteral("自然日"):QStringLiteral("工作日"))+QStringLiteral(" → ")+names[d.successor],QStringLiteral("硬约束")});
    for(const auto &t:all) {
        if(parents.contains(t.id))continue;
        if(t.earliestStart.isValid())rows.append({"temporal","date",t.name,QStringLiteral("不得早于 ")+t.earliestStart.toString("yyyy-MM-dd")+QStringLiteral(" 开始"),QStringLiteral("硬约束")});
        if(t.noisy)rows.append({"calendar","noise",t.name,QStringLiteral("产生噪音，必须按工作日历执行并避开休息日"),QStringLiteral("硬约束")});
        if(t.type==ActivityType::Milestone) {
            QString status=QStringLiteral("由关系计算");
            if(t.eventStatus==EventStatus::Pending)status=QStringLiteral("未满足，阻断后续");
            else if(t.eventStatus==EventStatus::Planned)status=QStringLiteral("预计 ")+t.eventTime.toString("yyyy-MM-dd'T'HH:mm");
            else if(t.eventStatus==EventStatus::Occurred)status=QStringLiteral("已发生 ")+t.eventTime.toString("yyyy-MM-dd'T'HH:mm");
            rows.append({"state","event",t.name,QStringLiteral("事件状态成为后续任务的开始门槛"),status});
        }
        if(t.crewRequired)rows.append({"resource","crew",t.name,QStringLiteral("需要具备“")+t.trade+QStringLiteral("”能力的班组"),QStringLiteral("排程时自动分配")});
        for(const auto &r:t.resources) {
            auto demand=r.demand;QString occupancy;
            if(r.type==ResourceType::Access && t.type!=ActivityType::Logistics) {
                if(t.spatialOccupancy==SpatialOccupancy::Normal){demand=0;occupancy=QStringLiteral("（正常共享）");}
                else if(t.spatialOccupancy==SpatialOccupancy::Close){demand=r.capacity;occupancy=QStringLiteral("（完全封闭）");}
                else {demand=t.trafficReduction;occupancy=QStringLiteral("（部分占道）");}
            }
            rows.append({r.type==ResourceType::Workface || r.type==ResourceType::Access?"spatial":"resource",token(r.type),t.name,
                QStringLiteral("占用 ")+r.name+occupancy+QStringLiteral("，需求 ")+QString::number(demand,'g')+QStringLiteral(" / 容量 ")+QString::number(r.capacity,'g'),r.enabled?QStringLiteral("可用"):QStringLiteral("资源已停用")});
        }
    }
    for(const auto &segment:pathSegments()) {
        QStringList conditions;if(segment.isWorkface)conditions.append(QStringLiteral("兼作施工任务作业面"));
        if(segment.availableFrom.isValid())conditions.append(segment.availableFrom.toString(Qt::ISODate)+QStringLiteral(" 起开放"));
        if(segment.availableUntil.isValid())conditions.append(segment.availableUntil.toString(Qt::ISODate)+QStringLiteral(" 后停用"));
        if(segment.activationEventId)conditions.append(QStringLiteral("“")+names.value(*segment.activationEventId,QStringLiteral("开放事件"))+QStringLiteral("”后开放"));
        if(segment.deactivationEventId)conditions.append(QStringLiteral("“")+names.value(*segment.deactivationEventId,QStringLiteral("停用事件"))+QStringLiteral("”时停用"));
        if(!conditions.isEmpty())rows.append({"spatial","dynamic_path",segment.name,conditions.join(QStringLiteral("；")),segment.enabled?QStringLiteral("可用"):QStringLiteral("已停用")});
    }
    for(const auto &crew:resources(ResourceType::Crew))for(const auto &exception:crewCalendarExceptions(crew.id))rows.append({"calendar","crew_calendar",crew.name,exception.date.toString(Qt::ISODate)+" "+(exception.working?QStringLiteral("班组上班"):QStringLiteral("班组休息")),exception.name.isEmpty()?QStringLiteral("手动设置"):exception.name});
    return rows;
}
}
