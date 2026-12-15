#include "planforge/database.h"
#include "workface_binding.h"
#include "interval_storage.h"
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
Rows summaryChildren(DatabaseSession &s,int id) {
    return s.rows(
        "WITH RECURSIVE subtree(id) AS (SELECT id FROM tasks WHERE parent_id=? "
        "UNION SELECT t.id FROM tasks t JOIN subtree d ON t.parent_id=d.id) "
        "SELECT t.id,t.name,t.duration_minutes,t.task_type,"
        "NOT EXISTS (SELECT 1 FROM tasks c WHERE c.parent_id=t.id) AS leaf "
        "FROM tasks t JOIN subtree d ON t.id=d.id ORDER BY t.sort_order,t.id",{id});
}
bool sameTaskName(const QVariant &name,const Rows &children) {
    return !children.isEmpty() && std::all_of(children.cbegin(),children.cend(),[&](const auto &child){
        return child["name"]==name;
    });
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
    task.name=cleanTaskName(task.name);
    token(task.type); token(task.calendar); token(task.eventStatus); token(task.spatialOccupancy);
    if (task.type!=ActivityType::Construction && task.type!=ActivityType::Logistics) task.independentCrew=false;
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
    if (id && s.rows("SELECT 1 FROM process_templates WHERE id=?",{*id}).isEmpty()) throw std::invalid_argument("所选工序不存在");
}
QVariantList taskValues(const Activity &task) {
    return {task.name,task.trade,std::max(1,int(std::ceil(task.durationMinutes/480.0))),task.durationMinutes/480.0,
        task.durationMinutes,token(task.type),token(task.eventStatus),nullableTime(task.eventTime),int(task.noisy),
        token(task.calendar),task.priority,nullableId(task.parentId),nullableConstraint(task.earliestStart),
        task.notes.isNull()?QStringLiteral(""):task.notes,nullableId(task.processTemplateId),token(task.spatialOccupancy),task.trafficReduction,int(task.independentCrew)};
}
void validateDependency(const Dependency &d) {
    token(d.calendar);
    if (!std::isfinite(d.lagDays) || d.lagDays<0) throw std::invalid_argument("关系间隔必须非负");
    const QStringList categories{"process","material","drawing","inspection","handover","legal","logistics"};
    if (!categories.contains(d.category)) throw std::invalid_argument("未知约束类别");
}
QMap<int, SuccessorDependencyStatus> inspectBatchDependencies(
    DatabaseSession &session, const Dependency &rule, const QVector<int> &targets, bool multiplePredecessors = false) {
    validateDependency(rule);
    const int fixed = multiplePredecessors ? rule.successor : rule.predecessor;
    QSet<int> leaves;
    for (const auto &row : session.rows("SELECT id FROM tasks t WHERE NOT EXISTS (SELECT 1 FROM tasks c WHERE c.parent_id=t.id)"))
        leaves.insert(row["id"].toInt());
    if (!leaves.contains(fixed)) throw std::invalid_argument("关系两端必须是末级任务或事件");

    QHash<int, QVector<int>> traversal;
    QHash<int, QVariantMap> existing;
    for (const auto &row : session.rows("SELECT predecessor_id, successor_id, lag_days, lag_unit, constraint_category FROM dependencies")) {
        const int before = row["predecessor_id"].toInt();
        const int after = row["successor_id"].toInt();
        const int candidate = multiplePredecessors ? before : after;
        const int anchor = multiplePredecessors ? after : before;
        traversal[candidate].append(anchor);
        if (anchor == fixed) existing.insert(candidate, row);
    }
    // Walk opposite to the proposed edge direction to find endpoints that would form a cycle.
    QSet<int> reachable;
    QVector<int> pending{fixed};
    while (!pending.isEmpty()) {
        const int id = pending.takeLast();
        if (reachable.contains(id)) continue;
        reachable.insert(id);
        pending += traversal.value(id);
    }

    QMap<int, SuccessorDependencyStatus> result;
    for (int id : targets) {
        using Status = SuccessorDependencyStatus;
        if (!leaves.contains(id)) result[id] = Status::InvalidTask;
        else if (reachable.contains(id)) result[id] = Status::Cycle;
        else if (auto row = existing.constFind(id); row != existing.cend()) {
            const bool same = row->value("lag_days").toDouble() == rule.lagDays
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
            matches.append({workface,workfaces.first()["name"].toString(),{},{},{}});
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
    return session.execute("INSERT INTO dependencies(predecessor_id,successor_id,relation_type,lag_days,lag_unit,constraint_category,source_type) VALUES(?,?,'FS',?,?,?,?)",
        {rule.predecessor, successor, rule.lagDays, token(rule.calendar), rule.category,source});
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
        a.independentCrew=row["independent_crew"].toBool();
        a.crewOccupancy=OccupancyMode(row["crew_occupancy"].toInt());
        a.crewRequired=a.type==ActivityType::Construction || a.type==ActivityType::Logistics;
        result.append(a);
    }
    const auto pool=resources();QMap<int,Resource> byResource;
    for (const auto &r:pool)byResource[r.id]=r;
    QMap<int,qsizetype> index;
    for(qsizetype i=0;i<result.size();++i)index[result[i].id]=i;
    session([&](DatabaseSession &s){
        for(const auto &row:s.rows("SELECT * FROM task_resource_demands ORDER BY resource_id")) {
            int task=row["task_id"].toInt(),resource=row["resource_id"].toInt();
            if(!index.contains(task) || !byResource.contains(resource))
                throw std::invalid_argument(QString("任务 %1 引用无效资源 %2").arg(task).arg(resource).toStdString());
            auto r=byResource[resource];r.occupancy=OccupancyMode(row["occupancy"].toInt());r.demand=row["demand_amount"].toDouble();
            r.phaseMinutes=row["phase_minutes"].toInt();if(!row["release_event_id"].isNull())r.releaseEventId=row["release_event_id"].toInt();
            result[index[task]].resources.append(r);
        }
    });
    session([&](DatabaseSession &session){
        for(const auto &row:session.rows("SELECT * FROM task_production"))
            result[index[row["task_id"].toInt()]].production={DurationMode(row["mode"].toInt()),row["quantity"].toDouble(),row["unit"].toString(),row["hourly_rate"].toDouble(),row["efficiency"].toDouble()};
        for(const auto &row:session.rows("SELECT * FROM actual_occupancy")){
            auto &x=result[index[row["task_id"].toInt()]].execution;
            int id=row["resource_id"].toInt();
            x.actualOccupancy[id]=detail::decodeIntervals(row["intervals"]).value();
            if(row["demand"].toDouble()!=1)x.actualDemand[id]=row["demand"].toDouble();
        }
        for(const auto &row:session.rows("SELECT * FROM activity_execution")){
            auto &execution=result[index.value(row["task_id"].toInt())].execution;
            execution.status=ExecutionStatus(row["status"].toInt());
            execution.actualStart=parseTime(row["actual_start"]);execution.actualFinish=parseTime(row["actual_finish"]);
            execution.resumeAt=parseTime(row["resume_at"]);
            if(!row["remaining_minutes"].isNull())execution.remainingDurationMinutes=row["remaining_minutes"].toInt();
            if(!row["completed_quantity"].isNull())execution.completedQuantity=row["completed_quantity"].toDouble();
            if(!row["actual_crew_id"].isNull())execution.actualCrewId=row["actual_crew_id"].toInt();
            execution.actualWorkIntervals=detail::decodeIntervals(row["intervals"]).value();
            execution.validate();
        }
        // Explicit history always wins. An imported preference is only used until the first publication.
        if(!scheduleRunId && !session.rows("SELECT 1 FROM sqlite_master WHERE type='table' "
                "AND name='imported_plan_preferences' AND NOT EXISTS (SELECT 1 FROM schedule_runs)").isEmpty()){
            for(const auto &row:session.rows("SELECT * FROM imported_plan_preferences")){
                auto id=row["task_id"].toInt();
                if(!index.contains(id))throw std::runtime_error("导入的历史偏好引用了不存在的任务");
                auto &task=result[index.value(id)];
                if(!row["start"].toString().isEmpty())
                    task.previousDates=Span{parseTime(row["start"]),parseTime(row["finish"])};
                if(!row["crew_id"].isNull())task.previousCrewId=row["crew_id"].toInt();
                task.previousProductiveIntervals=detail::decodeIntervals(row["intervals"]);
            }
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
void Database::saveProduction(int id,const ProductionModel &production,bool updateStandard){
    auto activity=task(id).value();
    if(updateStandard && (!activity.processTemplateId || production.mode!=DurationMode::QuantityDriven))throw std::invalid_argument("仅关联工序的工程量模式可保存标准生产率");
    if(activity.type==ActivityType::Milestone || (production.mode==DurationMode::QuantityDriven && !activity.needsSharedCrew()))throw std::invalid_argument("请选择普通活动，工程量模式要求共享班组");
    if(activity.execution.completedQuantity && !activity.production.unit.isEmpty() && activity.production.unit!=production.unit)throw std::invalid_argument("已填报工程量，不可直接变更单位");
    activity.production=production;forecastMinutes(activity);
    session([&](DatabaseSession &session){
        if(!session.rows("SELECT id FROM tasks WHERE parent_id=?",{id}).isEmpty())throw std::invalid_argument("汇总任务不单独计算工期");
        if(updateStandard)session.execute("INSERT OR REPLACE INTO process_productivity(template_id,unit,hourly_rate,efficiency) VALUES(?,?,?,?)",
            {*activity.processTemplateId,production.unit.trimmed(),production.unitsPerCrewHour,production.efficiency});
        session.execute("INSERT OR REPLACE INTO task_production(task_id,mode,quantity,unit,hourly_rate,efficiency) VALUES(?,?,?,?,?,?)",
            {id,int(production.mode),production.quantity,production.unit.trimmed().isEmpty()?QStringLiteral(""):production.unit.trimmed(),production.unitsPerCrewHour,production.efficiency});
    });
}
void Database::saveOccupancy(int id,OccupancyMode crew,const QVector<Resource> &demands){
    session([&](DatabaseSession &session){
        if(crew!=OccupancyMode::FullActivitySpan && crew!=OccupancyMode::ProductiveTime)
            throw std::invalid_argument("班组占用模式无效");
        QSet<int> seen;
        session.execute("UPDATE tasks SET crew_occupancy=? WHERE id=?",{int(crew),id});
        for(const auto &demand:demands){
            if(seen.contains(demand.id) || !std::isfinite(demand.demand) || demand.demand<=0 ||
               demand.occupancy<OccupancyMode::FullActivitySpan || demand.occupancy>OccupancyMode::UntilReleaseEvent)
                throw std::invalid_argument("重复资源或无效需求");
            seen.insert(demand.id);
            if((demand.occupancy==OccupancyMode::StartPhase || demand.occupancy==OccupancyMode::FinishPhase) && demand.phaseMinutes<=0)
                throw std::invalid_argument("阶段占用须填写正分钟数");
            if(demand.occupancy==OccupancyMode::UntilReleaseEvent && (!demand.releaseEventId || *demand.releaseEventId==id ||
                session.rows("SELECT id FROM tasks WHERE id=? AND task_type='milestone'",{*demand.releaseEventId}).isEmpty()))throw std::invalid_argument("请指定有效释放事件");
            if(session.execute("UPDATE task_resource_demands SET demand_amount=?,occupancy=?,phase_minutes=?,release_event_id=? WHERE task_id=? AND resource_id=?",
                {demand.demand,int(demand.occupancy),demand.phaseMinutes,nullableId(demand.releaseEventId),id,demand.id}).numRowsAffected()!=1)
                throw std::invalid_argument("任务资源需求已改变");
        }
    });
}
void Database::saveExecution(int id,const ActivityExecution &execution) {
    const auto settings=projectSettings();
    execution.validate(civil(settings.statusDate,settings.calendar().sessions.first().first));
    auto activity=task(id).value();activity.execution=execution;forecastMinutes(activity);
    session([&](DatabaseSession &session){
        if(session.rows("SELECT id FROM tasks WHERE id=? AND task_type!='milestone' AND NOT EXISTS(SELECT 1 FROM tasks WHERE parent_id=?)",{id,id}).isEmpty())
            throw std::invalid_argument("只能填报末级普通活动");
        if(execution.actualCrewId && session.rows("SELECT id FROM resources WHERE id=? AND resource_type='crew'",{*execution.actualCrewId}).isEmpty())throw std::invalid_argument("实际班组无效");
        session.execute("INSERT OR REPLACE INTO activity_execution(task_id,status,actual_start,actual_finish,resume_at,remaining_minutes,completed_quantity,intervals,actual_crew_id) VALUES(?,?,?,?,?,?,?,?,?)",
            {id,int(execution.status),execution.actualStart.toString(Qt::ISODateWithMs),execution.actualFinish.toString(Qt::ISODateWithMs),execution.resumeAt.toString(Qt::ISODateWithMs),nullableId(execution.remainingDurationMinutes),
             execution.completedQuantity?QVariant(*execution.completedQuantity):QVariant(),detail::encodeIntervals(execution.actualWorkIntervals),nullableId(execution.actualCrewId)});
        for(auto it=execution.actualOccupancy.cbegin();it!=execution.actualOccupancy.cend();++it)
            session.execute("INSERT INTO actual_occupancy(task_id,resource_id,intervals,demand) VALUES(?,?,?,?)",{id,it.key(),detail::encodeIntervals(it.value()),execution.actualDemand.value(it.key(),1)});
    });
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
        auto q=s.execute("INSERT INTO tasks(name,trade,duration,duration_days,duration_minutes,task_type,event_status,event_time,has_noise,calendar_type,priority,parent_id,constraint_start,notes,process_template_id,spatial_occupancy_mode,traffic_reduction,independent_crew,sort_order) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",values);
        id=q.lastInsertId().toInt(); replaceResources(s,id,resources);
    });
    return id;
}
bool Database::isWorkfaceSplitSummary(int summaryId) const {
    bool result=false;
    session([&](DatabaseSession &s){
        const auto rows=s.rows("SELECT name FROM tasks WHERE id=?",{summaryId});
        result=!rows.isEmpty() && sameTaskName(rows.first()["name"],summaryChildren(s,summaryId));
    });
    return result;
}
void Database::updateTask(int id,Activity task,std::optional<QVector<int>> resources,bool applyTrade,DurationEdit durationEdit) {
    session([&](DatabaseSession &s){
        const auto rows=s.rows("SELECT * FROM tasks WHERE id=?",{id});
        if (rows.isEmpty()) throw std::invalid_argument("任务不存在");
        const auto &previous=rows.first();
        const auto children=summaryChildren(s,id);
        const bool summary=!children.isEmpty();
        const bool split=sameTaskName(previous["name"],children);
        if (task.parentId && (*task.parentId==id || std::any_of(children.cbegin(),children.cend(),[&](const auto &child){
            return child["id"].toInt()==*task.parentId;
        }))) throw std::invalid_argument("任务不能移动到自身或后代下");
        if ((durationEdit==DurationEdit::SplitTotal && !split) || (durationEdit==DurationEdit::KeepSummary && !summary))
            throw std::invalid_argument("下级任务已变化，请重新打开编辑窗口");

        const bool typeChanged=split && previous["task_type"].toString()!=token(task.type);
        const bool event=task.type==ActivityType::Milestone;
        Rows workLeaves;
        qint64 currentMinutes=0;
        for (const auto &child:children) {
            if (!child["leaf"].toBool()) continue;
            const bool childEvent=child["task_type"].toString()=="milestone";
            if (!childEvent) currentMinutes+=child["duration_minutes"].toInt();
            if (!(typeChanged?event:childEvent)) workLeaves.append(child);
        }
        const int total=event && typeChanged?0:task.durationMinutes;
        const bool redistribute=summary && (durationEdit==DurationEdit::SplitTotal ||
            (durationEdit==DurationEdit::Existing && total!=currentMinutes) || typeChanged);
        if (redistribute && !split) {
            QSet<int> leaves;
            for (const auto &leaf:workLeaves) leaves.insert(leaf["id"].toInt());
            for (const auto &binding:taskWorkfaces(s))
                if (leaves.contains(binding["task_id"].toInt()))
                    throw std::invalid_argument("汇总工期由各作业面的执行任务汇总，请直接调整对应子任务的工期");
        }
        if (redistribute && (workLeaves.isEmpty()?total!=0:total<5*workLeaves.size()))
            throw std::invalid_argument("每项下级执行任务的工期至少为五分钟");

        if (summary && durationEdit!=DurationEdit::Existing) task.durationMinutes=previous["duration_minutes"].toInt();
        normalize(task,summary);
        validateTemplate(s,task.processTemplateId);
        const auto previousResources=taskResources(s,id);
        validateResources(s,resources.value_or(previousResources));
        QSet<int> workfaces;
        if (resources && (split || (task.parentId && !summary && !event)))
            for (const auto &row:s.rows(QString::fromLatin1(workfaceResourcesSql))) workfaces.insert(row["id"].toInt());
        if (resources && task.parentId && !summary && !event) {
            QSet<int> oldFaces(previousResources.cbegin(),previousResources.cend());
            QSet<int> updated(resources->cbegin(),resources->cend());
            oldFaces.intersect(workfaces);
            updated.intersect(workfaces);
            if (oldFaces.size()==1 && updated.size()!=1)
                throw std::invalid_argument("该执行任务必须保留一个作业面");
            if (oldFaces!=updated && !s.rows("SELECT 1 FROM dependencies WHERE source_type='workface_flow' AND (predecessor_id=? OR successor_id=?)",{id,id}).isEmpty())
                throw std::invalid_argument("该任务已有作业面流水关系，请先解除相关流水关系，再更换作业面");
        }

        const auto values=taskValues(task);
        const QStringList columns{"name","trade","duration","duration_days","duration_minutes","task_type",
            "event_status","event_time","has_noise","calendar_type","priority","parent_id","constraint_start",
            "notes","process_template_id","spatial_occupancy_mode","traffic_reduction","independent_crew"};
        QStringList assignments, childAssignments;
        QVariantList childValues;
        for (qsizetype i=0;i<columns.size();++i) {
            const auto &column=columns[i];
            assignments.append(column+"=?");
            if (!split || column=="parent_id" || column.startsWith("duration")) continue;
            const auto &before=previous[column];
            const auto &after=values[i];
            if (!typeChanged || (column!="event_status" && column!="event_time" && column!="has_noise" && column!="independent_crew")) {
                if (column=="constraint_start" && before.toString().left(10)==after.toString()) continue;
                if ((before.isNull() && after.isNull()) || before==after) continue;
            }
            childAssignments.append(column+"=?");
            childValues.append(after);
        }
        auto parentValues=values; parentValues.append(id);
        s.execute("UPDATE tasks SET "+assignments.join(',')+",updated_at=CURRENT_TIMESTAMP WHERE id=?",parentValues);

        QSet<int> sharedResources;
        bool syncResources=false;
        if (split && resources) {
            sharedResources=QSet<int>(resources->cbegin(),resources->cend())-workfaces;
            syncResources=sharedResources!=QSet<int>(previousResources.cbegin(),previousResources.cend())-workfaces;
            const auto existingFaces=QSet<int>(previousResources.cbegin(),previousResources.cend())&workfaces;
            const auto parentResources=sharedResources|existingFaces;
            replaceResources(s,id,QVector<int>(parentResources.cbegin(),parentResources.cend()));
        } else if (resources) replaceResources(s,id,*resources);

        for (const auto &child:children) {
            const int childId=child["id"].toInt();
            if (split) {
                if (!childAssignments.isEmpty()) {
                    auto bindings=childValues; bindings.append(childId);
                    s.execute("UPDATE tasks SET "+childAssignments.join(',')+",updated_at=CURRENT_TIMESTAMP WHERE id=?",bindings);
                }
                if (syncResources) {
                    const auto existing=taskResources(s,childId);
                    const auto updated=sharedResources|(QSet<int>(existing.cbegin(),existing.cend())&workfaces);
                    replaceResources(s,childId,QVector<int>(updated.cbegin(),updated.cend()));
                }
            } else {
                const auto constraint=nullableConstraint(task.earliestStart);
                const auto process=nullableId(task.processTemplateId);
                if (durationEdit==DurationEdit::Existing || previous["constraint_start"].toString().left(10)!=constraint.toString())
                    s.execute("UPDATE tasks SET constraint_start=?,updated_at=CURRENT_TIMESTAMP WHERE id=?",{constraint,childId});
                if (durationEdit==DurationEdit::Existing || previous["process_template_id"].toInt()!=process.toInt())
                    s.execute("UPDATE tasks SET process_template_id=?,updated_at=CURRENT_TIMESTAMP WHERE id=?",{process,childId});
                if (applyTrade) {
                    validateResources(s,taskResources(s,childId));
                    s.execute("UPDATE tasks SET trade=? WHERE id=?",{task.trade,childId});
                }
            }
        }
        if (typeChanged && event)
            for (const auto &child:children)
                s.execute("UPDATE tasks SET duration=1,duration_days=0,duration_minutes=0 WHERE id=?",{child["id"]});
        if (redistribute && !workLeaves.isEmpty()) {
            const double totalDays=total/480.0;
            double assignedDays=0;
            for (qsizetype i=0;i<workLeaves.size();++i) {
                double days;
                int minutes;
                if (split) {
                    minutes=total/workLeaves.size()+(i<total%workLeaves.size()?1:0);
                    days=minutes/480.0;
                } else {
                    days=std::round((i+1==workLeaves.size()?totalDays-assignedDays:totalDays/workLeaves.size())*1e6)/1e6;
                    assignedDays+=days;
                    minutes=int(std::nearbyint(days*480));
                }
                s.execute("UPDATE tasks SET duration=?,duration_days=?,duration_minutes=?,updated_at=CURRENT_TIMESTAMP WHERE id=?",
                    {int(std::ceil(days)),minutes/480.0,minutes,workLeaves[i]["id"]});
            }
        }
        if (split && redistribute) {
            const auto branch=s.rows(
                "WITH RECURSIVE ancestors(id,parent_id) AS (SELECT id,parent_id FROM tasks WHERE id=? "
                "UNION SELECT t.id,t.parent_id FROM tasks t JOIN ancestors a ON t.id=a.parent_id), "
                "branch(id) AS (SELECT id FROM ancestors WHERE parent_id IS NULL "
                "UNION SELECT t.id FROM tasks t JOIN branch b ON t.parent_id=b.id) "
                "SELECT SUM(t.duration_minutes) AS total FROM tasks t JOIN branch b ON t.id=b.id "
                "WHERE NOT EXISTS (SELECT 1 FROM tasks c WHERE c.parent_id=t.id)",{id});
            if (branch.first()["total"].toLongLong()>std::numeric_limits<int>::max())
                throw std::invalid_argument("汇总任务工期超出范围");
        }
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
                "constraint_start,process_template_id,spatial_occupancy_mode,traffic_reduction,independent_crew,sort_order,notes) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                {id,parent["name"],parent["trade"],int(std::ceil(days)),days,
                 split.durationMinutes,parent["task_type"],parent["has_noise"],parent["calendar_type"],parent["priority"],parent["constraint_start"],
                 parent["process_template_id"],parent["spatial_occupancy_mode"],parent["traffic_reduction"],parent["independent_crew"],order,parent["notes"]}).lastInsertId().toInt();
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
QVector<WorkfaceFlowMatch> Database::previewWorkfaceFlow(int predecessor,int successor,
                                                       std::optional<int> minimumLag) const {
    QVector<WorkfaceFlowMatch> matches;
    session([&](DatabaseSession &s){
        matches=matchWorkfaceFlow(s,predecessor,successor);
        if (!minimumLag) return;
        for (auto &match : matches) {
            if (!match.predecessor || !match.successor) continue;
            Dependency rule;
            rule.predecessor = *match.predecessor;
            rule.lagDays = *minimumLag;
            match.status = inspectBatchDependencies(s, rule, {*match.successor}).value(*match.successor);
        }
    });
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
            switch(inspectBatchDependencies(s,rule,{target}).value(target)) {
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
        d.lagDays=row["lag_days"].toDouble(); d.calendar=lagCalendar(row["lag_unit"].toString()); d.category=row["constraint_category"].toString();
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
    session([&](DatabaseSession &s) {result = inspectBatchDependencies(s, rule, successors);});
    return result;
}
namespace {
int insertBatchDependencies(DatabaseSession &session, Dependency rule, const QVector<int> &targets,
                            bool multiplePredecessors = false) {
    const auto statuses = inspectBatchDependencies(session, rule, targets, multiplePredecessors);
    int added = 0;
    for (auto it = statuses.cbegin(); it != statuses.cend(); ++it) {
        using Status = SuccessorDependencyStatus;
        switch (it.value()) {
        case Status::Existing: continue;
        case Status::Cycle: throw std::invalid_argument("新增关系会形成循环，请检查已有的前后关系。");
        case Status::Conflict: throw std::invalid_argument("所选任务之间已有不同的约束，请先调整原有关系。");
        case Status::InvalidTask: throw std::invalid_argument("所选任务已变更，请重新选择。");
        case Status::New: break;
        }
        if (multiplePredecessors) rule.predecessor = it.key();
        insertDependency(session, rule, multiplePredecessors ? rule.successor : it.key());
        ++added;
    }
    return added;
}
}

int Database::addSuccessorDependencies(const Dependency &rule, const QVector<int> &successors) {
    int added = 0;
    session([&](DatabaseSession &s) {added = insertBatchDependencies(s, rule, successors);});
    return added;
}
QMap<int, SuccessorDependencyStatus> Database::previewPredecessorDependencies(
    const Dependency &rule, const QVector<int> &predecessors) const {
    QMap<int, SuccessorDependencyStatus> result;
    session([&](DatabaseSession &s) {result = inspectBatchDependencies(s, rule, predecessors, true);});
    return result;
}
int Database::addPredecessorDependencies(const Dependency &rule, const QVector<int> &predecessors) {
    int added = 0;
    session([&](DatabaseSession &s) {added = insertBatchDependencies(s, rule, predecessors, true);});
    return added;
}
int Database::addWorkfaceSequence(const Dependency &rule, int summaryId, const QVector<int> &orderedTasks) {
    int added = 0;
    session([&](DatabaseSession &s) {
        const auto children = s.rows(
            "SELECT t.id FROM tasks t WHERE t.parent_id=? "
            "AND NOT EXISTS (SELECT 1 FROM tasks c WHERE c.parent_id=t.id) ORDER BY t.sort_order,t.id",
            {summaryId});
        QHash<int, QVector<int>> bindings;
        for (const auto &row : taskWorkfaces(s))
            bindings[row["task_id"].toInt()].append(row["workface_id"].toInt());
        QSet<int> seenFaces;
        QVector<int> currentOrder;
        for (const auto &child : children) {
            const int id = child["id"].toInt();
            const auto faces = bindings.value(id);
            if (faces.isEmpty()) continue;
            if (faces.size() != 1 || seenFaces.contains(faces.first()))
                throw std::invalid_argument("每个作业面必须对应唯一的末级施工任务。");
            seenFaces.insert(faces.first());
            currentOrder.append(id);
        }
        if (currentOrder.size() < 2 || currentOrder != orderedTasks)
            throw std::invalid_argument("工序下的作业面任务已变更，请重新选择工序。");
        auto edge = rule;
        for (qsizetype i = 1; i < currentOrder.size(); ++i) {
            edge.predecessor = currentOrder[i - 1];
            added += insertBatchDependencies(s, edge, {currentOrder[i]});
        }
    });
    return added;
}
void Database::updateDependency(int id,const Dependency &d) {
    validateDependency(d);
    session([&](DatabaseSession &s){s.execute("UPDATE dependencies SET predecessor_id=?,successor_id=?,lag_days=?,lag_unit=?,constraint_category=? WHERE id=?",{d.predecessor,d.successor,d.lagDays,token(d.calendar),d.category,id});});
}
void Database::deleteDependencies(const QVector<int> &ids) {
    session([&](DatabaseSession &s){for (int id:ids) s.execute("DELETE FROM dependencies WHERE id=?",{id});});
}
}
