#include "planforge/text/pfl.h"
#include <QJsonArray>

namespace pf::text {
QString timestamp(QDateTime t){
    return t.toString(t.time().msec()?"yyyy-MM-dd'T'HH:mm:ss.zzz":t.time().second()?"yyyy-MM-dd'T'HH:mm:ss":"yyyy-MM-dd'T'HH:mm");
}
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

Object report(const Input &input,const ScheduleResult &result,int only){
    const auto &m=input.model;
    QSet<int> parents;
    QMap<int,QString> ids,resources;
    for(auto &a:m.tasks){
        ids[a.id]=activityId(a);
        if(a.parentId)parents.insert(*a.parentId);
        for(auto &v:a.resources)resources[v.id]=resourceId(v);
    }
    if(m.availableResources)for(auto &v:*m.availableResources)resources[v.id]=resourceId(v);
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
    int scheduled=0;
    QDateTime last;
    for(auto &a:m.tasks){
        int id=a.id;
        bool event=a.type==ActivityType::Milestone,summary=parents.contains(id);
        if(result.pendingTaskIds.contains(id))pending.append(ids[id]);
        if(result.impossible.contains(id))impossible.append(ids[id]);
        if(!summary && result.dates.contains(id)){
            ++scheduled;last=std::max(last,result.dates[id].finish);
        }
        if(only && only!=id)continue;
        const auto &x=a.execution;
        Value actual,forecast;
        if(!summary && !event){
            actual=Object{{"start",when(x.actualStart)},{"finish",when(x.actualFinish)},
                {"completed_quantity",number(x.completedQuantity)},{"crew_id",crew(x.actualCrewId.value_or(0))},
                {"work_intervals",intervals(x.actualWorkIntervals)},{"occupancy",occupied(x.actualOccupancy,&x)}};
        }else if(event && a.eventStatus==EventStatus::Occurred)actual=Object{{"time",when(a.eventTime)}};
        if(result.forecast.contains(id)){
            auto f=interval(result.forecast[id]);f["remaining_minutes"]=number(forecastMinutes(a));forecast=f;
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
        Array conflicts;
        for(const auto &c:result.conflicts.value(id)){
            Array blockers;
            for(int other:c.blockers)blockers.append(ids.value(other));
            conflicts.append(Object{{"code",c.code},{"resource_id",c.resourceId?Value(resources.value(c.resourceId)):Value()},
                {"material_id",c.materialId?Value("M"+QString::number(c.materialId)):Value()},
                {"blocking_tasks",blockers},{"window",interval(c.window)}});
        }
        row["conflicts"]=conflicts;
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
    Object summary{{"scheduled_leaf_count",scheduled},{"pending_leaf_count",pending.size()},
        {"forecast_finish",result.isComplete()?when(last):Value()},{"scheduled_subset_finish",when(last)}};
    return {{"result_schema_version",1},{"input_format_version",1},{"status",statusOf(result.status).name},
        {"termination_reason",result.termination},{"candidate_count",result.candidates},{"verified_count",result.verified},
        {"publishable",result.publishable()},{"complete",result.isComplete()},{"project",project},{"summary",summary},
        {"tasks",tasks},{"pending_task_ids",pending},{"impossible",impossible},{"violations",violations},
        {"historical_conflicts",history},{"site_timeline",Array::fromStringList(result.siteTimeline)},{"diagnostics",Array{}}};
}
}
