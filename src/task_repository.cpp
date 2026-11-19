#include "planforge/database.h"
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace {
using namespace pf;
QVariant nullableId(std::optional<int> value) {return value ? QVariant(*value) : QVariant(QMetaType::fromType<int>());}
QVariant nullableTime(QDateTime value) {return value.isValid()?QVariant(value.toString("yyyy-MM-dd'T'HH:mm")):QVariant(QMetaType::fromType<QString>());}
QVariant nullableConstraint(QDateTime value) {return value.isValid()?QVariant(value.date().toString(Qt::ISODate)):QVariant(QMetaType::fromType<QString>());}
QDateTime parseConstraint(const QVariant &value,QTime dayStart) {
    const auto text=value.toString();if(text.isEmpty())return {};
    const auto date=QDate::fromString(text.left(10),Qt::ISODate);if(!date.isValid())throw std::invalid_argument("数据库中的最早开始日期无效");
    // Constraints are dates; older native builds also stored the then-current start time.
    return civil(date,dayStart);
}
QDateTime parseTime(const QVariant &value) {
    auto text=value.toString();
    if (text.isEmpty()) return {};
    auto time=QDateTime::fromString(text,Qt::ISODate);
    if (!time.isValid()) time=pf::civil(QDate::fromString(text,Qt::ISODate),QTime(8,0));
    if (!time.isValid()) throw std::invalid_argument("数据库中的任务时间无效");
    return pf::civil(time.date(),time.time());
}
QVector<int> descendants(DatabaseSession &s,int id) {
    QVector<int> result;
    for (const auto &row:s.rows("WITH RECURSIVE descendants(id) AS (SELECT id FROM tasks WHERE parent_id=? UNION SELECT t.id FROM tasks t JOIN descendants d ON t.parent_id=d.id) SELECT id FROM descendants",{id})) result.append(row["id"].toInt());
    return result;
}
void validateResources(DatabaseSession &s,const QVector<int> &ids) {
    for (auto id:ids) {
        auto rows=s.rows("SELECT resource_type FROM resources WHERE id=?",{id});
        if (rows.isEmpty()) throw std::invalid_argument("所选资源不存在");
        if (rows.first()["resource_type"].toString()=="crew") throw std::invalid_argument("班组由排程器自动分配，不能作为占用资源指定");
    }
}
QVector<int> taskResources(DatabaseSession &s,int id) {
    QVector<int> ids;
    for (const auto &row:s.rows("SELECT resource_id FROM task_resource_demands WHERE task_id=?",{id})) ids.append(row["resource_id"].toInt());
    return ids;
}
void replaceResources(DatabaseSession &s,int id,const QVector<int> &resources) {
    QSet<int> added(resources.begin(),resources.end());
    for (int existing:taskResources(s,id)) {
        if (!added.remove(existing))
            s.execute("DELETE FROM task_resource_demands WHERE task_id=? AND resource_id=?",{id,existing});
    }
    for (int resource:added)
        s.execute("INSERT INTO task_resource_demands(task_id,resource_id,demand_amount) VALUES(?,?,1)",{id,resource});
}
void normalize(Activity &task,bool zeroSummary=false) {
    token(task.type); token(task.calendar); token(task.eventStatus); token(task.spatialOccupancy);
    if (task.type==ActivityType::Milestone) {task.durationMinutes=0; task.noisy=false;}
    else {
        if (task.durationMinutes<0 || (task.durationMinutes==0 && !zeroSummary)) throw std::invalid_argument("非里程碑工期必须大于零");
        task.eventStatus=EventStatus::Derived; task.eventTime={};
    }
    if (task.eventStatus==EventStatus::Derived || task.eventStatus==EventStatus::Pending) task.eventTime={};
    else if (!task.eventTime.isValid()) throw std::invalid_argument("预计或已发生事件必须填写发生时间");
    task.trade=task.trade.trimmed(); if (task.trade.isEmpty()) task.trade="杂工";
    if (!std::isfinite(task.trafficReduction)) throw std::invalid_argument("通行容量减量无效");
    task.trafficReduction=std::max(0.0,task.trafficReduction);
}
void validateTemplate(DatabaseSession &s,std::optional<int> id) {
    if (id && s.rows("SELECT 1 FROM process_templates WHERE id=?",{*id}).isEmpty()) throw std::invalid_argument("所选工艺不存在");
}
QVariantList taskValues(const Activity &task) {
    return {task.name,task.trade,std::max(1,int(std::ceil(task.durationMinutes/480.0))),task.durationMinutes/480.0,
        task.durationMinutes,token(task.type),token(task.eventStatus),nullableTime(task.eventTime),int(task.noisy),
        token(task.calendar),task.priority,nullableId(task.parentId),nullableConstraint(task.earliestStart),
        task.notes.isNull()?QStringLiteral(""):task.notes,nullableId(task.processTemplateId),token(task.spatialOccupancy),task.trafficReduction};
}
void validateDependency(const Dependency &d) {
    token(d.type); token(d.calendar);
    if (!std::isfinite(d.lagDays) || d.lagDays<0) throw std::invalid_argument("关系间隔必须非负");
    const QStringList categories{"process","material","drawing","inspection","handover","legal","logistics"};
    if (!categories.contains(d.category)) throw std::invalid_argument("未知约束类别");
}
}
namespace pf {
Rows Database::taskRows() const {
    Rows result; session([&](DatabaseSession &s){result=s.rows("SELECT * FROM tasks ORDER BY sort_order,id");}); return result;
}
QVector<Activity> Database::tasks(std::optional<int> scheduleRunId) const {
    QVector<Activity> result;
    const auto dayStart=projectSettings().calendar(calendarExceptionMap()).sessions.first().first;
    for (const auto &row:taskRows()) {
        Activity a;
        a.id=row["id"].toInt(); a.name=row["name"].toString(); a.durationMinutes=row["duration_minutes"].toInt();
        if (!row["parent_id"].isNull()) a.parentId=row["parent_id"].toInt();
        a.type=activityType(row["task_type"].toString()); a.calendar=calendarType(row["calendar_type"].toString());
        a.eventStatus=eventStatus(row["event_status"].toString()); a.eventTime=parseTime(row["event_time"]);
        a.earliestStart=parseConstraint(row["constraint_start"],dayStart); a.noisy=row["has_noise"].toBool();
        a.trade=row["trade"].toString(); a.notes=row["notes"].toString(); a.priority=row["priority"].toInt(); a.sortOrder=row["sort_order"].toInt();
        if (!row["process_template_id"].isNull()) a.processTemplateId=row["process_template_id"].toInt();
        if (!row["work_template_step_id"].isNull()) a.workTemplateStepId=row["work_template_step_id"].toInt();
        if (!row["template_instance_id"].isNull()) a.templateInstanceId=row["template_instance_id"].toInt();
        if (!row["route_template_id"].isNull()) a.routeTemplateId=row["route_template_id"].toInt();
        a.spatialOccupancy=spatialOccupancy(row["spatial_occupancy_mode"].toString()); a.trafficReduction=row["traffic_reduction"].toDouble();
        a.crewRequired=a.type==ActivityType::Construction || a.type==ActivityType::Logistics;
        result.append(a);
    }
    const auto pool=resources();QMap<int,Resource> byResource;
    for (const auto &r:pool)byResource[r.id]=r;
    QMap<int,qsizetype> index;
    for(qsizetype i=0;i<result.size();++i)index[result[i].id]=i;
    session([&](DatabaseSession &s){
        for(const auto &row:s.rows("SELECT task_id,resource_id,demand_amount FROM task_resource_demands ORDER BY resource_id")) {
            int task=row["task_id"].toInt(),resource=row["resource_id"].toInt();
            if(!index.contains(task) || !byResource.contains(resource))continue;
            auto r=byResource[resource];r.demand=row["demand_amount"].toDouble();result[index[task]].resources.append(r);
        }
    });
    const auto prior=scheduleResults(scheduleRunId);
    for(auto &task:result)if(prior.contains(task.id)) {
        task.previousDates=prior[task.id].dates;task.previousCrewId=prior[task.id].crewId;task.previousProductiveIntervals=prior[task.id].productiveIntervals;
        if(task.previousCrewId && byResource.contains(*task.previousCrewId))task.assignedCrew=byResource[*task.previousCrewId];
    }
    // Summary work totals are read-time presentation values, never writes to tasks.
    QVector<qsizetype> remainingChildren(result.size());
    for (const auto &task:result)
        if (task.parentId && index.contains(*task.parentId)) ++remainingChildren[index[*task.parentId]];
    QVector<qint64> totals(result.size());
    QVector<qsizetype> ready;
    for (qsizetype i=0;i<result.size();++i)
        if (remainingChildren[i]==0) ready.append(i);
    while (!ready.isEmpty()) {
        const auto child=ready.takeLast();
        const auto &task=result[child];
        if (!task.parentId || !index.contains(*task.parentId)) continue;
        const auto parent=index[*task.parentId];
        totals[parent]+=task.durationMinutes;
        if (--remainingChildren[parent]==0) {
            if (totals[parent]>std::numeric_limits<int>::max() || totals[parent]<0)
                throw std::invalid_argument("汇总任务工期超出范围");
            result[parent].durationMinutes=int(totals[parent]);
            ready.append(parent);
        }
    }
    return result;
}
int Database::addTask(Activity task,const QVector<int> &resources) {
    normalize(task); int id=0;
    session([&](DatabaseSession &s){
        if (task.parentId) {
            auto parent=s.rows("SELECT constraint_start,process_template_id FROM tasks WHERE id=?",{*task.parentId});
            if (!parent.isEmpty()) {
                if (!task.earliestStart.isValid()) task.earliestStart=parseTime(parent.first()["constraint_start"]);
                if (!task.processTemplateId && !parent.first()["process_template_id"].isNull()) task.processTemplateId=parent.first()["process_template_id"].toInt();
            }
        }
        validateTemplate(s,task.processTemplateId); validateResources(s,resources);
        auto values=taskValues(task);
        values.append(s.rows("SELECT COALESCE(MAX(sort_order),0)+10 AS next FROM tasks").first()["next"]);
        auto q=s.execute("INSERT INTO tasks(name,trade,duration,duration_days,duration_minutes,task_type,event_status,event_time,has_noise,calendar_type,priority,parent_id,constraint_start,notes,process_template_id,spatial_occupancy_mode,traffic_reduction,sort_order) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",values);
        id=q.lastInsertId().toInt(); replaceResources(s,id,resources);
    });
    return id;
}
void Database::updateTask(int id,Activity task,std::optional<QVector<int>> resources,bool applyTrade) {
    session([&](DatabaseSession &s){
        const auto descendantsOfTask=descendants(s,id);
        if (task.parentId && (*task.parentId==id || descendantsOfTask.contains(*task.parentId))) throw std::invalid_argument("任务不能移动到自身或后代下");
        Rows workLeaves;
        qint64 currentMinutes=0;
        if (!descendantsOfTask.isEmpty()) {
            workLeaves=s.rows(
                "WITH RECURSIVE subtree(id) AS (SELECT id FROM tasks WHERE parent_id=? "
                "UNION SELECT t.id FROM tasks t JOIN subtree d ON t.parent_id=d.id) "
                "SELECT t.id,t.duration_minutes FROM tasks t JOIN subtree d ON t.id=d.id "
                "WHERE t.task_type<>'milestone' AND NOT EXISTS (SELECT 1 FROM tasks c WHERE c.parent_id=t.id) "
                "ORDER BY t.sort_order,t.id",{id});
            for (const auto &leaf:workLeaves) currentMinutes+=leaf["duration_minutes"].toInt();
        }
        normalize(task,!descendantsOfTask.isEmpty() && currentMinutes==0);
        validateTemplate(s,task.processTemplateId);
        validateResources(s,resources.value_or(taskResources(s,id)));
        if (applyTrade) for (auto child:descendantsOfTask) validateResources(s,taskResources(s,child));
        const double duration=task.durationMinutes/480.0;
        bool redistribute=!descendantsOfTask.isEmpty() && task.durationMinutes!=currentMinutes;
        if (redistribute && (workLeaves.isEmpty() || double(task.durationMinutes)/workLeaves.size()<5))
            throw std::invalid_argument("每个施工段不能少于五分钟");
        auto values=taskValues(task); values.append(id);
        s.execute("UPDATE tasks SET name=?,trade=?,duration=?,duration_days=?,duration_minutes=?,task_type=?,event_status=?,event_time=?,has_noise=?,calendar_type=?,priority=?,parent_id=?,constraint_start=?,notes=?,process_template_id=?,spatial_occupancy_mode=?,traffic_reduction=?,updated_at=CURRENT_TIMESTAMP WHERE id=?",values);
        if (redistribute) {
            // Match the reference's six-decimal day distribution before minute rounding.
            double assigned=0;
            for (qsizetype i=0;i<workLeaves.size();++i) {
                double days=std::round((i+1==workLeaves.size()?duration-assigned:duration/workLeaves.size())*1e6)/1e6;
                assigned+=days; int minutes=int(std::nearbyint(days*480));
                s.execute("UPDATE tasks SET duration=?,duration_days=?,duration_minutes=?,updated_at=CURRENT_TIMESTAMP WHERE id=?",{std::max(1,int(std::ceil(days))),minutes/480.0,minutes,workLeaves[i]["id"]});
            }
        }
        for (int child:descendantsOfTask) {
            s.execute("UPDATE tasks SET constraint_start=?,process_template_id=?,updated_at=CURRENT_TIMESTAMP WHERE id=?",{nullableConstraint(task.earliestStart),nullableId(task.processTemplateId),child});
            if (applyTrade) s.execute("UPDATE tasks SET trade=? WHERE id=?",{task.trade,child});
        }
        if (resources) replaceResources(s,id,*resources);
    });
}
void Database::deleteTask(int id) {
    session([&](DatabaseSession &s){
        // Clear dynamic path gates for all cascaded descendants as well.
        auto ids=descendants(s,id); ids.append(id);
        for (int removed:ids) {
            s.execute("UPDATE path_segments SET activation_event_id=NULL WHERE activation_event_id=?",{removed});
            s.execute("UPDATE path_segments SET deactivation_event_id=NULL WHERE deactivation_event_id=?",{removed});
        }
        s.execute("DELETE FROM tasks WHERE id=?",{id});
    });
}
QVector<int> Database::descendantIds(int id) const {
    QVector<int> result; session([&](DatabaseSession &s){result=descendants(s,id);}); return result;
}
QVector<int> Database::splitTask(int id,int count) {
    QVector<int> ids;
    session([&](DatabaseSession &s){
        auto rows=s.rows("SELECT * FROM tasks WHERE id=?",{id});
        if (rows.isEmpty()) throw std::invalid_argument("任务不存在");
        if (!s.rows("SELECT 1 FROM tasks WHERE parent_id=?",{id}).isEmpty()) throw std::invalid_argument("任务已经包含施工段");
        if (count<2) throw std::invalid_argument("至少需要两个施工段");
        const auto &task=rows.first();
        auto total=task["duration_days"].toDouble(); if (total==0) total=task["duration"].toDouble();
        if (total/count<1.0/96) throw std::invalid_argument("施工段不能短于五分钟");
        double assigned=0;
        for (int i=0;i<count;++i) {
            double days=std::round((i+1==count?total-assigned:total/count)*1e6)/1e6; assigned+=days;
            int minutes=int(std::nearbyint(days*480));
            auto q=s.execute("INSERT INTO tasks(parent_id,name,trade,duration,duration_days,duration_minutes,task_type,has_noise,calendar_type,priority,constraint_start,process_template_id,spatial_occupancy_mode,traffic_reduction,sort_order,notes) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,'')",
                {id,task["name"].toString()+QStringLiteral("（%1段）").arg(i+1),task["trade"],std::max(1,int(std::ceil(days))),minutes/480.0,minutes,
                 task["task_type"],task["has_noise"],task["calendar_type"],task["priority"],task["constraint_start"],task["process_template_id"],task["spatial_occupancy_mode"],task["traffic_reduction"],(i+1)*10});
            auto child=q.lastInsertId().toInt(); ids.append(child);
            s.execute("INSERT INTO task_resource_demands(task_id,resource_id,demand_amount) "
                      "SELECT ?,resource_id,demand_amount FROM task_resource_demands WHERE task_id=?",{child,id});
        }
        s.execute("UPDATE dependencies SET successor_id=? WHERE successor_id=?",{ids.first(),id});
        s.execute("UPDATE dependencies SET predecessor_id=? WHERE predecessor_id=?",{ids.last(),id});
    }); return ids;
}
QVector<int> Database::createFlowRelations(int predecessor,int successor,int lag) {
    if (predecessor==successor || lag<0) throw std::invalid_argument("流水工序或间隔无效");
    QVector<int> ids;
    session([&](DatabaseSession &s){
        auto before=s.rows("SELECT id,name FROM tasks WHERE parent_id=? ORDER BY sort_order,id",{predecessor});
        auto after=s.rows("SELECT id,name FROM tasks WHERE parent_id=? ORDER BY sort_order,id",{successor});
        if (before.size()<2 || before.size()!=after.size()) throw std::invalid_argument("两道工序必须有相同且不少于两个施工段");
        for (qsizetype i=0;i<before.size();++i) {
            int a=before[i]["id"].toInt(), b=after[i]["id"].toInt();
            if (!s.rows("SELECT 1 FROM tasks WHERE parent_id=? OR parent_id=?",{a,b}).isEmpty()) throw std::invalid_argument("流水工序只能包含一层施工段");
            const auto existing=s.rows("SELECT id,relation_type,lag_days,lag_unit FROM dependencies WHERE predecessor_id=? AND successor_id=?",{a,b});
            if (!existing.isEmpty()) {
                const auto &relation=existing.first();
                if (relation["relation_type"].toString()!="FS" || relation["lag_days"].toDouble()!=lag ||
                    relation["lag_unit"].toString()!="calendar_day")
                    throw std::invalid_argument(QStringLiteral("“%1”到“%2”已有不同的约束，请先在“约束关系”中调整。")
                        .arg(before[i]["name"].toString(),after[i]["name"].toString()).toStdString());
                ids.append(relation["id"].toInt());
                continue;
            }
            ids.append(s.execute("INSERT INTO dependencies(predecessor_id,successor_id,relation_type,lag_days,lag_unit) VALUES(?,?,'FS',?,'calendar_day')",{a,b,lag}).lastInsertId().toInt());
        }
    }); return ids;
}
void Database::moveTask(int id,std::optional<int> parentId,std::optional<int> beforeId) {
    session([&](DatabaseSession &s){
        auto rows=s.rows("SELECT parent_id FROM tasks WHERE id=?",{id});
        if (rows.isEmpty()) throw std::invalid_argument("要移动的任务不存在");
        auto oldParent=rows.first()["parent_id"];
        if (parentId) {
            if (*parentId==id || descendants(s,id).contains(*parentId)) throw std::invalid_argument("不能移动到自身或后代下");
            auto parent=s.rows("SELECT constraint_start FROM tasks WHERE id=?",{*parentId});
            if (parent.isEmpty()) throw std::invalid_argument("目标任务不存在");
            if (!s.rows("SELECT 1 FROM dependencies WHERE predecessor_id=? OR successor_id=?",{*parentId,*parentId}).isEmpty()) throw std::invalid_argument("目标任务已有关系，不能直接变为汇总任务");
            if (!parent.first()["constraint_start"].isNull() && !parent.first()["constraint_start"].toString().isEmpty()) {
                auto ids=descendants(s,id); ids.append(id);
                for (int child:ids) s.execute("UPDATE tasks SET constraint_start=?,updated_at=CURRENT_TIMESTAMP WHERE id=?",{parent.first()["constraint_start"],child});
            }
        }
        s.execute("UPDATE tasks SET parent_id=?,updated_at=CURRENT_TIMESTAMP WHERE id=?",{nullableId(parentId),id});
        auto renumber=[&](const QVariant &parent,bool moving) {
            QVector<int> siblings;
            for (const auto &row:s.rows("SELECT id FROM tasks WHERE parent_id IS ? AND id<>? ORDER BY sort_order,id",{parent,moving?id:-1})) siblings.append(row["id"].toInt());
            if (moving) {auto index=beforeId?siblings.indexOf(*beforeId):-1; siblings.insert(index<0?siblings.size():index,id);}
            for (qsizetype i=0;i<siblings.size();++i) s.execute("UPDATE tasks SET sort_order=? WHERE id=?",{(i+1)*10,siblings[i]});
        };
        if (oldParent!=nullableId(parentId)) renumber(oldParent,false);
        renumber(nullableId(parentId),true);
    });
}
QVector<Dependency> Database::dependencies() const {
    QVector<Dependency> result;
    session([&](DatabaseSession &s){for (const auto &row:s.rows("SELECT * FROM dependencies ORDER BY id")) {
        Dependency d; d.predecessor=row["predecessor_id"].toInt(); d.successor=row["successor_id"].toInt();
        d.type=relationType(row["relation_type"].toString()); d.lagDays=row["lag_days"].toDouble(); d.calendar=lagCalendar(row["lag_unit"].toString()); d.category=row["constraint_category"].toString();
        d.id=row["id"].toInt();d.sourceType=row["source_type"].toString();
        if(!row["template_relation_id"].isNull())d.templateRelationId=row["template_relation_id"].toInt();
        if(!row["work_template_step_relation_id"].isNull())d.workTemplateStepRelationId=row["work_template_step_relation_id"].toInt();
        result.append(d);
    }}); return result;
}
int Database::addDependency(const Dependency &d) {
    validateDependency(d); int id=0;
    session([&](DatabaseSession &s){id=s.execute("INSERT INTO dependencies(predecessor_id,successor_id,relation_type,lag_days,lag_unit,constraint_category) VALUES(?,?,?,?,?,?)",{d.predecessor,d.successor,token(d.type),d.lagDays,token(d.calendar),d.category}).lastInsertId().toInt();}); return id;
}
void Database::updateDependency(int id,const Dependency &d) {
    validateDependency(d);
    session([&](DatabaseSession &s){s.execute("UPDATE dependencies SET predecessor_id=?,successor_id=?,relation_type=?,lag_days=?,lag_unit=?,constraint_category=? WHERE id=?",{d.predecessor,d.successor,token(d.type),d.lagDays,token(d.calendar),d.category,id});});
}
void Database::deleteDependencies(const QVector<int> &ids) {
    session([&](DatabaseSession &s){for (int id:ids) s.execute("DELETE FROM dependencies WHERE id=?",{id});});
}
}
