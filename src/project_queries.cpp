#include "planforge/database.h"
#include <QSet>
#include <algorithm>
#include <stdexcept>

namespace pf {
std::optional<Activity> Database::task(int id) const {
    for (const auto &task:tasks()) if (task.id==id) return task;
    return std::nullopt;
}
QVector<Activity> Database::leafTasks() const {
    auto all=tasks();QSet<int> parents;for(const auto &t:all)if(t.parentId)parents.insert(*t.parentId);
    QVector<Activity> result;for(const auto &t:all)if(!parents.contains(t.id))result.append(t);return result;
}
QVector<Activity> Database::directChildren(int id) const {QVector<Activity> result;for(const auto &t:tasks())if(t.parentId==id)result.append(t);return result;}
QVector<Activity> Database::flowSummaries() const {
    const auto all=tasks();
    QSet<int> parents;
    for(const auto &task:all) if(task.parentId) parents.insert(*task.parentId);
    QSet<int> candidates;
    for(const auto &task:all) {
        if(task.parentId && !parents.contains(task.id) &&
           std::any_of(task.resources.cbegin(),task.resources.cend(),[](const Resource &resource){return resource.servesAsWorkface();}))
            candidates.insert(*task.parentId);
    }
    QVector<Activity> result;
    for(const auto &task:all) if(candidates.contains(task.id)) result.append(task);
    return result;
}
QVector<int> Database::flowDependencyIds(int id) const {
    QVector<int> result;session([&](DatabaseSession &s){
        const auto rows=s.rows("SELECT p.parent_id AS predecessor_parent_id,s.parent_id AS successor_parent_id,d.source_type FROM dependencies d JOIN tasks p ON p.id=d.predecessor_id JOIN tasks s ON s.id=d.successor_id WHERE d.id=?",{id});
        if(rows.isEmpty() || rows.first()["predecessor_parent_id"].isNull() || rows.first()["successor_parent_id"].isNull() || rows.first()["predecessor_parent_id"]==rows.first()["successor_parent_id"])
            throw std::invalid_argument("请选择两道工序之间的一条流水关系");
        const auto &selected=rows.first();
        const auto group=s.rows("SELECT d.id,d.source_type FROM dependencies d JOIN tasks p ON p.id=d.predecessor_id JOIN tasks s ON s.id=d.successor_id WHERE p.parent_id=? AND s.parent_id=? ORDER BY d.id",
            {selected["predecessor_parent_id"],selected["successor_parent_id"]});
        const bool byWorkface=selected["source_type"].toString()=="workface_flow";
        if(!byWorkface && std::any_of(group.cbegin(),group.cend(),[](const QVariantMap &row){return row["source_type"].toString()=="workface_flow";}))
            throw std::invalid_argument("请选择一条来源为“作业面流水”的关系");
        for(const auto &row:group)
            if(!byWorkface || row["source_type"].toString()=="workface_flow") result.append(row["id"].toInt());
    });return result;
}
QVector<CalendarException> Database::crewCalendarExceptions(int id) const {
    QVector<CalendarException> result;
    session([&](DatabaseSession &s){
        for(const auto &r:s.rows("SELECT * FROM crew_calendar_exceptions WHERE resource_id=? ORDER BY exception_date",{id})) {
            CalendarException entry{QDate::fromString(r["exception_date"].toString(),Qt::ISODate),
                                    r["is_working"].toBool(),r["name"].toString()};
            if (!r["daily_capacity"].isNull()) entry.capacity=r["daily_capacity"].toInt();
            result.append(entry);
        }
    });
    return result;
}
QVector<ConstraintRow> Database::constraintOverview() const {
    auto all=tasks();QMap<int,QString> names;QSet<int> parents;
    for(const auto &t:all)if(t.parentId)parents.insert(*t.parentId);
    for(const auto &t:all)names[t.id]=t.displayName(parents.contains(t.id));
    QVector<ConstraintRow> rows;
    for(const auto &d:dependencies()) rows.append({"temporal",d.category,names[d.successor],names[d.predecessor]+QStringLiteral(" → FS + ")+QString::number(d.lagDays)+" "+(d.calendar==LagCalendar::CalendarDay?QStringLiteral("自然日"):QStringLiteral("工作日"))+QStringLiteral(" → ")+names[d.successor],QStringLiteral("硬约束")});
    for(const auto &t:all) {
        if(parents.contains(t.id))continue;
        if(t.earliestStart.isValid())rows.append({"temporal","date",names[t.id],QStringLiteral("不得早于 ")+t.earliestStart.toString("yyyy-MM-dd")+QStringLiteral(" 开始"),QStringLiteral("硬约束")});
        if(t.noisy)rows.append({"calendar","noise",names[t.id],QStringLiteral("产生噪音，必须按工作日历执行并避开休息日"),QStringLiteral("硬约束")});
        if(t.type==ActivityType::Milestone) {
            QString status=QStringLiteral("由关系计算");
            if(t.eventStatus==EventStatus::Pending)status=QStringLiteral("未满足，阻断后续");
            else if(t.eventStatus==EventStatus::Planned)status=QStringLiteral("预计 ")+t.eventTime.toString("yyyy-MM-dd'T'HH:mm");
            else if(t.eventStatus==EventStatus::Occurred)status=QStringLiteral("已发生 ")+t.eventTime.toString("yyyy-MM-dd'T'HH:mm");
            rows.append({"state","event",names[t.id],QStringLiteral("事件状态成为后续任务的开始门槛"),status});
        }
        if(t.needsSharedCrew())rows.append({"resource","crew",names[t.id],QStringLiteral("需要具备“")+t.trade+QStringLiteral("”能力的班组"),QStringLiteral("排程时自动分配")});
        for(const auto &r:t.resources) {
            auto demand=r.demand;QString occupancy;
            if(r.type==ResourceType::Access && t.type!=ActivityType::Logistics) {
                if(t.spatialOccupancy==SpatialOccupancy::Normal){demand=0;occupancy=QStringLiteral("（正常共享）");}
                else if(t.spatialOccupancy==SpatialOccupancy::Close){demand=r.capacity;occupancy=QStringLiteral("（完全封闭）");}
                else {demand=t.trafficReduction;occupancy=QStringLiteral("（部分占道）");}
            }
            rows.append({r.type==ResourceType::Workface || r.type==ResourceType::Access?"spatial":"resource",token(r.type),names[t.id],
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
