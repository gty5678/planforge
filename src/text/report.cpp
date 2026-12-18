#include "common.h"
#include <QJsonArray>

namespace pf::text {
namespace {
using Object=QJsonObject;
using Array=QJsonArray;
using Value=QJsonValue;
Value when(QDateTime t){return t.isValid()?Value(timestamp(t)):Value();}
Object interval(Span part){return {{"start",when(part.start)},{"finish",when(part.finish)}};}
Array intervals(const QVector<Span> &parts){
    Array out;for(auto p:parts)out.append(interval(p));return out;
}
template<class T> Value number(std::optional<T> value){return value?Value(*value):Value();}
Value crew(int id){return id?Value("C"+QString::number(id)):Value();}
struct Status {const char *name;int code;};
Status statusOf(ScheduleStatus status){
    switch(status){
    case ScheduleStatus::Feasible:return {"feasible",0};
    case ScheduleStatus::Partial:return {"partial",10};
    case ScheduleStatus::Infeasible:return {"infeasible",11};
    case ScheduleStatus::Invalid:return {"invalid",12};
    case ScheduleStatus::Diagnostic:return {"diagnostic",13};
    case ScheduleStatus::Cancelled:return {"cancelled",14};
    }
    throw std::logic_error("未知排程状态");
}
}
int exitCode(ScheduleStatus s){return statusOf(s).code;}

Object report(const Input &input,const ScheduleResult &result,int only,CriticalPathResult *chainOut){
    const auto &m=input.model;
    QSet<int> parents;
    QMap<int,QString> ids,resources;
    for(auto &a:m.tasks){
        ids[a.id]=activityId(a);
        if(a.parentId)parents.insert(*a.parentId);
        for(auto &v:a.resources)resources[v.id]=resourceId(v);
    }
    if(m.availableResources)for(auto &v:*m.availableResources)resources[v.id]=resourceId(v);
    auto taskIds=[&](const QVector<int> &values){
        Array out;for(int id:values)out.append(ids.value(id));return out;
    };
    auto causeJson=[&](int id,const ScheduleConflict &c,QString severity){
        return Object{{"task_id",id?Value(ids.value(id)):Value()},{"code",c.code},{"severity",severity},
            {"resource_id",c.resourceId?Value(resources.value(c.resourceId)):Value()},
            {"material_id",c.materialId?Value("M"+QString::number(c.materialId)):Value()},
            {"space_id",c.spaceId?Value(resources.value(c.spaceId)):Value()},
            {"flag",c.flag?Value(flags.value(int(*c.flag))):Value()},{"state",number(c.state)},
            {"blocking_tasks",taskIds(c.blockers)},{"event_id",c.eventId?Value(ids.value(c.eventId)):Value()},
            {"window",interval(c.window)},{"release_at",when(c.releaseAt)},{"ready_at",when(c.readyAt)},
            {"required",number(c.required)},{"available",number(c.available)},{"delay_minutes",Value()},
            {"source",c.source},{"binding",c.binding}};
    };
    auto occupied=[&](const QMap<int,QVector<Span>> &map,const ActivityExecution *actual=nullptr){
        Array list;
        for(auto [id,parts]:map.asKeyValueRange()){
            Object entry{{"resource_id",resources.value(id)},{"intervals",intervals(parts)}};
            if(actual)entry["demand"]=actual->actualDemand.value(id,1);
            list.append(entry);
        }
        return list;
    };
    Array tasks,pending,impossible,violations,history;
    QMap<int,const Activity *> orderedTasks;
    for(const auto &a:m.tasks)orderedTasks[a.id]=&a;
    for(auto task:orderedTasks){
        const auto &a=*task;
        int id=a.id;
        bool event=a.type==ActivityType::Milestone,summary=parents.contains(id);
        if(result.pendingTaskIds.contains(id))pending.append(ids[id]);
        if(result.impossible.contains(id))impossible.append(ids[id]);
        if(only && only!=id)continue;
        const auto x=result.actuals.value(id);
        Value actual,forecast;
        if(!summary && !event){
            actual=Object{{"start",when(x.actualStart)},{"finish",when(x.actualFinish)},
                {"completed_quantity",number(x.completedQuantity)},{"crew_id",crew(x.actualCrewId.value_or(0))},
                {"work_intervals",intervals(x.actualWorkIntervals)},{"occupancy",occupied(x.actualOccupancy,&x)}};
        }else if(event && a.eventStatus==EventStatus::Occurred)actual=Object{{"time",when(result.dates.value(id).start)}};
        if(result.forecast.contains(id)){
            auto f=interval(result.forecast[id]);f["remaining_minutes"]=result.remainingMinutes.contains(id)?Value(result.remainingMinutes[id]):Value();forecast=f;
        }
        Array reserved;
        const auto reservations=result.reservations.value(id);
        for(auto [mid,q]:reservations.asKeyValueRange())
            reserved.append(Object{{"material_id","M"+QString::number(mid)},{"quantity",q}});
        Object row{{"id",ids[id]},{"name",a.name},{"kind",summary?"summary":event?"event":"activity"},
            {"execution_status",event || summary?Value():Value(executionName(x.status))},
            {"event_status",event?Value(token(a.eventStatus)):Value()},{"actual",actual},{"forecast",forecast},
            {"summary_span",summary && result.dates.contains(id)?Value(interval(result.dates[id])):Value()},
            {"crew_id",crew(result.crewAssignments.value(id))},{"productive_intervals",intervals(result.productiveIntervals.value(id))},
            {"occupancy",occupied(result.occupancy.value(id))},{"material_reservations",reserved},
            {"pending",result.pending.contains(id)},{"pending_reason",result.pending.value(id)},
            {"reason",result.reasons.value(id)},{"violations",Array::fromStringList(result.violations.value(id))},
            {"historical_conflicts",Array::fromStringList(result.historicalConflicts.value(id))}};
        Array bindings;
        for(const auto &q:a.requirements)bindings.append(resources.value(q.resourceId));
        for(const auto &r:a.resources)bindings.append(resourceId(r));
        row["bound_resource_ids"]=bindings;
        row["shared_crew_required"]=!summary && !event && a.needsSharedCrew();
        if(!event && !summary)row["duration_mode"]=modes.at(int(a.production.mode));
        Array conflicts,conditions,drivers;
        for(const auto &c:result.conflicts.value(id))conflicts.append(causeJson(id,c,"warning"));
        for(const auto &c:result.causes.value(id)){
            auto item=causeJson(id,c,"info");
            conditions.append(item);
            if(c.binding)drivers.append(item);
        }
        row["conflicts"]=conflicts;
        row["constraints"]=conditions;
        row["driving_constraints"]=drivers;
        row["pending_roots"]=taskIds(result.pendingRoots.value(id));
        row["downstream"]=taskIds(result.downstream.value(id));
        if(only){
            Array links;
            for(auto &d:m.dependencies)if(d.successor==id)
                links.append(Object{{"predecessor",ids[d.predecessor]},{"lag_days",d.lagDays},{"calendar",token(d.calendar)},{"category",d.category}});
            row["predecessors"]=links;
        }
        tasks.append(row);
    }
    auto issues=[&](const QMap<int,QStringList> &map,Array &array){
        for(auto [id,list]:map.asKeyValueRange())for(auto &message:list)
            array.append(Object{{"task",id?Value(ids.value(id)):Value()},{"message",message}});
    };
    issues(result.violations,violations);issues(result.historicalConflicts,history);
    Object project{{"name",input.name},{"start",when(m.projectStart)},{"objective",token(input.options.optimizationGoal)},
        {"data_date",input.options.statusDate.isValid()?Value(input.options.statusDate.toString(Qt::ISODate)):Value()}};
    const auto &v=result.objectives;
    Object summary{{"defined_resource_ids",Array::fromStringList(resources.values())},{"scheduled_leaf_count",v.scheduled},{"pending_leaf_count",pending.size()},
        {"forecast_finish",when(v.finish)},{"scheduled_subset_finish",when(v.subsetFinish)}};
    Array ledger,stats,attempts,diagnostics;
    for(const auto &e:result.timeline){
        Object row{{"kind",e.kind},{"time",when(e.time)},{"source",e.source},
            {"task_id",e.taskId?Value(ids.value(e.taskId)):Value()}};
        if(e.flag){
            row["space_id"]=resources.value(e.entityId);
            row["flag"]=flags.value(int(*e.flag));row["state"]=number(e.state);
        }else{
            row["material_id"]="M"+QString::number(e.entityId);
            row["quantity"]=number(e.quantity);row["unit"]=e.unit;
        }
        ledger.append(row);
    }
    for(auto [id,u]:result.usage.asKeyValueRange())
        stats.append(Object{{"resource_id",resources.value(id)},{"window",interval(u.window)},
            {"basis","forecast_nominal_wall_hours"},{"peak",u.peak},{"load_hours",u.loadHours},
            {"capacity_hours",u.capacityHours},{"utilization",number(u.utilization)},{"binding_count",u.bindingCount}});
    Object metrics{{"scheduled",v.scheduled},{"pending",v.pending},{"pending_penalty",v.pendingPenalty},
        {"forecast_finish",when(v.finish)},{"scheduled_subset_finish",when(v.subsetFinish)},
        {"start_deviation_ms",number(v.startDeviationMs)},{"finish_deviation_ms",number(v.finishDeviationMs)},
        {"crew_changes",number(v.crewChanges)},{"switches",v.switches},{"location_proxy",v.locationProxy},
        {"crew_idle_ms",number(v.crewIdleMs)},{"late_days",number(v.lateDays)}};
    const auto &info=result.search;
    for(auto [index,map]:info.attempts.asKeyValueRange())for(auto [id,list]:map.asKeyValueRange()){
        if(only && id!=only)continue;
        for(const auto &c:list){
            auto item=causeJson(id,c,"info");item["candidate"]=index;attempts.append(item);
        }
    }
    auto diagnostic=[&](const CauseMap &typed,const QMap<int,QStringList> &messages,bool fact){
        for(auto [id,list]:messages.asKeyValueRange()){
            for(const auto &item:typed.value(id))diagnostics.append(causeJson(id,item,fact?"warning":"error"));
            if(typed.value(id).size()<list.size()){
                ScheduleConflict other{fact?"HISTORICAL_CONFLICT":"VALIDATION_FAILED",0,{},{}};
                other.source=fact?"fact":"forecast";
                diagnostics.append(causeJson(id,other,fact?"warning":"error"));
            }
        }
    };
    diagnostic(result.hardIssues,result.violations,false);
    diagnostic(result.factIssues,result.historicalConflicts,true);
    Object search{{"requested",token(info.requested)},{"strategy",info.selectedCandidate?Value(token(info.strategy)):Value()},
        {"selected_candidate",info.selectedCandidate?Value(info.selectedCandidate):Value()},{"fallback",info.fallback},
        {"fallback_reason",info.fallback?Value(info.fallbackReason):Value()},
        {"max_candidates",info.maxCandidates},{"repair_depth",info.repairDepth},{"max_iterations",info.maxIterations},
        {"timeout_ms",info.timeoutMs},{"horizon_days",info.horizonDays},{"elapsed_ms",info.elapsedMs},
        {"finish_cost_ms",number(info.finishCostMs)},{"attempt_conflicts",attempts}};
    auto path=criticalPath(m.tasks,m.dependencies,result,m.calendar,input.options.crewMaxDailyHours);
    if(chainOut)*chainOut=path;
    auto ordered=path.taskIds.values();std::sort(ordered.begin(),ordered.end());
    Object chain{{"method","binding_constraints"},{"float_calculated",false},{"task_ids",taskIds(ordered)}};
    if(input.options.requiredFinish.isValid())project["required_finish"]=input.options.requiredFinish.toString(Qt::ISODate);
    return {{"result_schema_version",1},{"input_format_version",1},{"status",statusOf(result.status).name},
        {"termination_reason",result.termination},{"candidate_count",result.candidates},{"verified_count",result.verified},
        {"publishable",result.publishable()},{"complete",result.isComplete()},{"project",project},{"summary",summary},
        {"tasks",tasks},{"pending_task_ids",pending},{"impossible",impossible},{"violations",violations},
        {"historical_conflicts",history},{"site_timeline",Array::fromStringList(result.siteTimeline)},{"diagnostics",diagnostics},
        {"objectives",metrics},{"search",search},{"control_chain",chain},{"timeline",ledger},{"resource_usage",stats}};
}
}
