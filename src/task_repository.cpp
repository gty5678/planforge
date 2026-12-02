#include "planforge/database.h"
#include "workface_binding.h"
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
QMap<int, SuccessorDependencyStatus> inspectSuccessorDependencies(
    DatabaseSession &session, const Dependency &rule, const QVector<int> &successors) {
    validateDependency(rule);
    QSet<int> leaves;
    for (const auto &row : session.rows("SELECT id FROM tasks t WHERE NOT EXISTS (SELECT 1 FROM tasks c WHERE c.parent_id=t.id)"))
        leaves.insert(row["id"].toInt());
    if (!leaves.contains(rule.predecessor)) throw std::invalid_argument("前置任务必须是末级任务或事件");

    QHash<int, QVector<int>> incoming;
    QHash<int, QVariantMap> existing;
    for (const auto &row : session.rows("SELECT predecessor_id, successor_id, relation_type, lag_days, lag_unit, constraint_category FROM dependencies")) {
        const int before = row["predecessor_id"].toInt();
        const int after = row["successor_id"].toInt();
        incoming[after].append(before);
        if (before == rule.predecessor) existing.insert(after, row);
    }
    // A common predecessor creates a cycle only when an added target can already reach it.
    QSet<int> ancestors;
    QVector<int> pending{rule.predecessor};
    while (!pending.isEmpty()) {
        const int id = pending.takeLast();
        if (ancestors.contains(id)) continue;
        ancestors.insert(id);
        pending += incoming.value(id);
    }

    QMap<int, SuccessorDependencyStatus> result;
    for (int id : successors) {
        using Status = SuccessorDependencyStatus;
        if (!leaves.contains(id)) result[id] = Status::InvalidTask;
        else if (ancestors.contains(id)) result[id] = Status::Cycle;
        else if (auto row = existing.constFind(id); row != existing.cend()) {
            const bool same = row->value("relation_type").toString() == token(rule.type)
                && row->value("lag_days").toDouble() == rule.lagDays
                && (rule.lagDays == 0 || row->value("lag_unit").toString() == token(rule.calendar))
                && row->value("constraint_category").toString() == rule.category;
            result[id] = same ? Status::Existing : Status::Conflict;
        } else result[id] = Status::New;
    }
    return result;
}
QVector<WorkfaceFlowMatch> matchWorkfaceFlow(DatabaseSession &session,int predecessor,int successor) {
    if(predecessor==successor) throw std::invalid_argument("请选择两道不同的工序");
    const auto children=session.rows(
        "SELECT t.id,t.name,t.parent_id,EXISTS (SELECT 1 FROM tasks c WHERE c.parent_id=t.id) AS summary "
        "FROM tasks t WHERE t.parent_id IN (?,?) ORDER BY t.sort_order,t.id",{predecessor,successor});
    QHash<int,Rows> bindings;
    for(const auto &row:taskWorkfaces(session)) bindings[row["task_id"].toInt()].append(row);

    QVector<WorkfaceFlowMatch> matches;
    QHash<int,qsizetype> byWorkface;
    int before=0,after=0;
    for(const auto &child:children) {
        const int id=child["id"].toInt();
        const auto workfaces=bindings.value(id);
        if(child["summary"].toBool() || workfaces.size()!=1)
            throw std::invalid_argument(QStringLiteral("“%1”必须是绑定唯一作业面的执行任务").arg(child["name"].toString()).toStdString());
        const int workface=workfaces.first()["workface_id"].toInt();
        if(!byWorkface.contains(workface)) {
            byWorkface.insert(workface,matches.size());
            matches.append({workface,workfaces.first()["name"].toString(),{},{}});
        }
        auto &match=matches[byWorkface[workface]];
        auto &endpoint=child["parent_id"].toInt()==predecessor?match.predecessor:match.successor;
        if(endpoint)
            throw std::invalid_argument(QStringLiteral("“%1”在同一道工序中有多条执行任务，请先明确交接对象").arg(match.name).toStdString());
        endpoint=id;
        if(child["parent_id"].toInt()==predecessor) ++before;
        else ++after;
    }
    if(!before || !after) throw std::invalid_argument("两道工序都需要有按作业面拆分的子任务");
    std::sort(matches.begin(),matches.end(),[](const WorkfaceFlowMatch &left,const WorkfaceFlowMatch &right){
        return left.workfaceId<right.workfaceId;
    });
    return matches;
}

QSqlQuery insertDependency(DatabaseSession &session, const Dependency &rule, int successor,const QString &source=QStringLiteral("manual")) {
    return session.execute("INSERT INTO dependencies(predecessor_id,successor_id,relation_type,lag_days,lag_unit,constraint_category,source_type) VALUES(?,?,?,?,?,?,?)",
        {rule.predecessor, successor, token(rule.type), rule.lagDays, token(rule.calendar), rule.category,source});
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
        a.manualOrder=row["manual_order"].toBool();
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
        const auto previousResources=taskResources(s,id);
        validateResources(s,resources.value_or(previousResources));
        if(resources && task.parentId && descendantsOfTask.isEmpty() && task.type!=ActivityType::Milestone) {
            QSet<int> workfaces;
            for(const auto &row:s.rows(QString::fromLatin1(workfaceResourcesSql))) workfaces.insert(row["id"].toInt());
            QSet<int> previous(previousResources.cbegin(),previousResources.cend());
            QSet<int> updated(resources->cbegin(),resources->cend());
            previous.intersect(workfaces);
            updated.intersect(workfaces);
            if(previous.size()==1 && updated.size()!=1)
                throw std::invalid_argument("该执行任务必须保留一个作业面");
            if(previous!=updated && !s.rows("SELECT 1 FROM dependencies WHERE source_type='workface_flow' AND (predecessor_id=? OR successor_id=?)",{id,id}).isEmpty())
                throw std::invalid_argument("该任务已有作业面流水关系，请先解除相关流水关系，再更换作业面");
        }
        if (applyTrade) for (auto child:descendantsOfTask) validateResources(s,taskResources(s,child));
        const double duration=task.durationMinutes/480.0;
        bool redistribute=!descendantsOfTask.isEmpty() && task.durationMinutes!=currentMinutes;
        if(redistribute) {
            QSet<int> leaves;
            for(const auto &leaf:workLeaves) leaves.insert(leaf["id"].toInt());
            for(const auto &binding:taskWorkfaces(s))
                if(leaves.contains(binding["task_id"].toInt()))
                    throw std::invalid_argument("汇总工期由各作业面的执行任务汇总，请直接调整对应子任务的工期");
        }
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
QVector<int> Database::splitTaskByWorkfaces(int id,const QVector<WorkfaceSplit> &splits) {
    QVector<int> created;
    if(splits.isEmpty()) return created;
    session([&](DatabaseSession &s) {
        const auto parents=s.rows("SELECT * FROM tasks WHERE id=?",{id});
        if(parents.isEmpty()) throw std::invalid_argument("任务不存在");
        const auto &parent=parents.first();
        if(parent["task_type"].toString()=="milestone" || !parent["work_template_step_id"].isNull() || !parent["route_template_id"].isNull()
           || parent["template_instance_id"].toInt()==id)
            throw std::invalid_argument("事件、模板实例和路线步骤不能按作业面拆分");
        if(!s.rows("SELECT 1 FROM dependencies WHERE (predecessor_id=? OR successor_id=?) AND source_type<>'manual'",{id,id}).isEmpty())
            throw std::invalid_argument("该任务已有自动生成的关系，请先调整对应的流水或模板关系，再按作业面拆分");

        QMap<int,QVariantMap> workfaces;
        for(const auto &row:s.rows(QString::fromLatin1(workfaceResourcesSql))) workfaces.insert(row["id"].toInt(),row);
        QSet<int> occupied;
        for(const auto &row:s.rows(
            QStringLiteral("SELECT t.name,COUNT(w.id) AS bindings,MIN(w.id) AS workface_id FROM tasks t "
                           "LEFT JOIN task_resource_demands d ON d.task_id=t.id LEFT JOIN (%1) w ON w.id=d.resource_id "
                           "WHERE t.parent_id=? AND t.task_type<>'milestone' GROUP BY t.id").arg(QString::fromLatin1(workfaceResourcesSql)),{id})) {
            if(row["bindings"].toInt()!=1)
                throw std::invalid_argument(QStringLiteral("现有子任务“%1”没有唯一的作业面，请先补齐绑定，再添加新的作业面").arg(row["name"].toString()).toStdString());
            occupied.insert(row["workface_id"].toInt());
        }

        int order=s.rows("SELECT COALESCE(MAX(sort_order),0) AS position FROM tasks WHERE parent_id=?",{id}).first()["position"].toInt();
        const auto demands=s.rows("SELECT resource_id,demand_amount FROM task_resource_demands WHERE task_id=?",{id});
        for(const auto &split:splits) {
            if(occupied.contains(split.workfaceId)) continue;
            const auto workface=workfaces.value(split.workfaceId);
            if(workface.isEmpty() || !workface["enabled"].toBool()) throw std::invalid_argument("所选作业面不存在或已停用");
            if(split.durationMinutes<5) throw std::invalid_argument("每个作业面的工期至少为五分钟");
            const double days=split.durationMinutes/480.0;
            order+=10;
            const int child=s.execute(
                "INSERT INTO tasks(parent_id,name,trade,duration,duration_days,duration_minutes,task_type,has_noise,calendar_type,priority,"
                "constraint_start,process_template_id,spatial_occupancy_mode,traffic_reduction,sort_order,notes) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                {id,workface["name"].toString()+QStringLiteral(" · ")+parent["name"].toString(),parent["trade"],int(std::ceil(days)),days,
                 split.durationMinutes,parent["task_type"],parent["has_noise"],parent["calendar_type"],parent["priority"],parent["constraint_start"],
                 parent["process_template_id"],parent["spatial_occupancy_mode"],parent["traffic_reduction"],order,parent["notes"]}).lastInsertId().toInt();
            s.execute("INSERT INTO task_resource_demands(task_id,resource_id,demand_amount) VALUES(?,?,1)",{child,split.workfaceId});
            for(const auto &demand:demands)
                if(!workfaces.contains(demand["resource_id"].toInt()))
                    s.execute("INSERT INTO task_resource_demands(task_id,resource_id,demand_amount) VALUES(?,?,?)",
                        {child,demand["resource_id"],demand["demand_amount"]});
            created.append(child);
            occupied.insert(split.workfaceId);
        }
        if(!created.isEmpty()) {
            // Keep the same incoming and outgoing attachment points as the former segment split.
            s.execute("UPDATE dependencies SET successor_id=? WHERE successor_id=?",{created.first(),id});
            s.execute("UPDATE dependencies SET predecessor_id=? WHERE predecessor_id=?",{created.last(),id});
        }
    });
    return created;
}
QVector<WorkfaceFlowMatch> Database::previewWorkfaceFlow(int predecessor,int successor) const {
    QVector<WorkfaceFlowMatch> matches;
    session([&](DatabaseSession &s){matches=matchWorkfaceFlow(s,predecessor,successor);});
    return matches;
}
QVector<int> Database::createFlowRelations(int predecessor,int successor,int lag) {
    if(lag<0) throw std::invalid_argument("间隔不能为负数");
    QVector<int> ids;
    session([&](DatabaseSession &s){
        for(const auto &match:matchWorkfaceFlow(s,predecessor,successor)) {
            if(!match.predecessor || !match.successor) continue;
            Dependency rule;
            rule.predecessor=*match.predecessor;
            rule.lagDays=lag;
            const int target=*match.successor;
            switch(inspectSuccessorDependencies(s,rule,{target}).value(target)) {
            case SuccessorDependencyStatus::New:
                ids.append(insertDependency(s,rule,target,"workface_flow").lastInsertId().toInt());
                break;
            case SuccessorDependencyStatus::Existing:
                ids.append(s.rows("SELECT id FROM dependencies WHERE predecessor_id=? AND successor_id=?",{rule.predecessor,target}).first()["id"].toInt());
                break;
            case SuccessorDependencyStatus::Cycle:
                throw std::invalid_argument(QStringLiteral("“%1”的流水关系会形成循环").arg(match.name).toStdString());
            case SuccessorDependencyStatus::Conflict:
            case SuccessorDependencyStatus::InvalidTask:
                throw std::invalid_argument(QStringLiteral("“%1”已有不同的关系，请先调整该作业面的约束").arg(match.name).toStdString());
            }
        }
        if(ids.isEmpty()) throw std::invalid_argument("两道工序没有共同的作业面");
    });
    return ids;
}
void Database::moveTask(int id,std::optional<int> parentId,std::optional<int> beforeId,
                        const QVector<int> &displayedSiblings) {
    session([&](DatabaseSession &s){
        auto rows=s.rows("SELECT parent_id FROM tasks WHERE id=?",{id});
        if (rows.isEmpty()) throw std::invalid_argument("要移动的任务不存在");
        auto oldParent=rows.first()["parent_id"];
        if (parentId) {
            if (*parentId==id || descendants(s,id).contains(*parentId)) throw std::invalid_argument("不能移动到自身或后代下");
            auto parent=s.rows("SELECT constraint_start FROM tasks WHERE id=?",{*parentId});
            if (parent.isEmpty()) throw std::invalid_argument("目标任务不存在");
            if (!s.rows("SELECT 1 FROM dependencies WHERE predecessor_id=? OR successor_id=?",{*parentId,*parentId}).isEmpty()) throw std::invalid_argument("目标任务已有关系，不能直接变为汇总任务");
            if (oldParent!=nullableId(parentId) && !parent.first()["constraint_start"].toString().isEmpty()) {
                auto ids=descendants(s,id); ids.append(id);
                for (int child:ids) s.execute("UPDATE tasks SET constraint_start=?,updated_at=CURRENT_TIMESTAMP WHERE id=?",{parent.first()["constraint_start"],child});
            }
        }
        s.execute("UPDATE tasks SET parent_id=?,updated_at=CURRENT_TIMESTAMP WHERE id=?",{nullableId(parentId),id});
        auto renumber=[&](const QVariant &parent,bool moving) {
            QVector<int> siblings;
            for (const auto &row:s.rows("SELECT id FROM tasks WHERE parent_id IS ? AND id<>? ORDER BY sort_order,id",{parent,moving?id:-1})) siblings.append(row["id"].toInt());
            if (moving) {
                QHash<int,qsizetype> positions;
                for (qsizetype i=0;i<displayedSiblings.size();++i) positions.insert(displayedSiblings[i],i);
                std::stable_sort(siblings.begin(),siblings.end(),[&](int a,int b){
                    return positions.value(a,displayedSiblings.size())<positions.value(b,displayedSiblings.size());
                });
                const auto index=beforeId?siblings.indexOf(*beforeId):-1;
                siblings.insert(index<0?siblings.size():index,id);
                s.execute("UPDATE tasks SET manual_order=1 WHERE parent_id IS ?",{parent});
            }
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
    session([&](DatabaseSession &s){id=insertDependency(s,d,d.successor).lastInsertId().toInt();}); return id;
}
QMap<int, SuccessorDependencyStatus> Database::previewSuccessorDependencies(
    const Dependency &rule, const QVector<int> &successors) const {
    QMap<int, SuccessorDependencyStatus> result;
    session([&](DatabaseSession &s) {result = inspectSuccessorDependencies(s, rule, successors);});
    return result;
}
int Database::addSuccessorDependencies(const Dependency &rule, const QVector<int> &successors) {
    int added = 0;
    session([&](DatabaseSession &s) {
        const auto status = inspectSuccessorDependencies(s, rule, successors);
        for (auto it = status.cbegin(); it != status.cend(); ++it) {
            if (it.value() == SuccessorDependencyStatus::Existing) continue;
            if (it.value() != SuccessorDependencyStatus::New)
                throw std::invalid_argument("部分任务的关系无效或已有不同约束，请核对预览后再保存。");
            insertDependency(s, rule, it.key());
            ++added;
        }
    });
    return added;
}
void Database::updateDependency(int id,const Dependency &d) {
    validateDependency(d);
    session([&](DatabaseSession &s){s.execute("UPDATE dependencies SET predecessor_id=?,successor_id=?,relation_type=?,lag_days=?,lag_unit=?,constraint_category=? WHERE id=?",{d.predecessor,d.successor,token(d.type),d.lagDays,token(d.calendar),d.category,id});});
}
void Database::deleteDependencies(const QVector<int> &ids) {
    session([&](DatabaseSession &s){for (int id:ids) s.execute("DELETE FROM dependencies WHERE id=?",{id});});
}
}
