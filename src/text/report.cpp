#include "common.h"
#include "planforge/site_conditions.h"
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
    auto m=input.model;
    QMap<int,Resource> pool;
    QMap<int,QString> names;
    QMap<int,const Activity *> definitions;
    for(const auto &a:input.model.tasks)if(!a.methods.isEmpty())definitions.insert(a.id,&a);
    if(m.availableResources)for(const auto &r:*m.availableResources)pool[r.id]=r;
    if(!result.methods.isEmpty())for(auto &a:m.tasks)if(result.methods.contains(a.id)){
        int method=result.methods.value(a.id);
        names[a.id]=a.methods.value(method).name;
        a=effectiveActivity(a,method,pool);
    }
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
    struct Usage {double demand=0,consumed=0;QString unit;};
    QMap<int,QMap<int,Usage>> usage;
    for(const auto &entry:m.site.stock){
        if(entry.kind!=StockKind::Demand && entry.kind!=StockKind::Consumed)continue;
        auto &u=usage[entry.taskId][entry.materialId];
        u.unit=entry.unit;
        if(entry.kind==StockKind::Demand)u.demand+=entry.quantity;
        else u.consumed+=entry.quantity;
    }
    QMap<int,Array> spaceRules;
    auto site=compiledSite(SchedulingEngine::normalize(m,input.options));
    for(qsizetype i=0;i<site.spaceRequirements.size();++i){
        const auto &rule=site.spaceRequirements[i];
        spaceRules[rule.taskId].append(Object{{"space_id",resources.value(rule.spaceId)},
            {"flag",flags.value(int(rule.flag))},{"required",rule.value},{"implicit",i>=m.site.spaceRequirements.size()}});
    }
    // One count per activity and family. A link alone is never a binding cause.
    struct Coverage {
        QSet<QString> objects,used;
        int linked=0,binding=0,blocked=0;
    };
    QMap<QString,Coverage> coverage;
    const QStringList families{"crew","resource","space","material","event","time"};
    for(const auto &key:families)coverage.insert(key,{});
    auto resourceFamily=[](QString id)->QString{
        if(id.startsWith('C'))return "crew";
        if(id.startsWith('S'))return "space";
        return "resource";
    };
    for(const auto &key:resources)coverage[resourceFamily(key)].objects.insert(key);
    for(const auto &a:input.model.tasks)for(const auto &v:a.methods)for(const auto &q:v.requirements)
        coverage["resource"].used.insert(resources.value(q.resourceId));
    for(const auto &mat:site.materials)coverage["material"].objects.insert("M"+QString::number(mat.id));
    for(const auto &key:ids)if(key.startsWith("EV"))coverage["event"].objects.insert(key);
    QMap<int,QSet<QString>> gates;
    for(const auto &edge:m.dependencies)if(ids.value(edge.predecessor).startsWith("EV"))
        gates[edge.successor].insert(ids.value(edge.predecessor));
    QMap<QPair<int,SpaceFlag>,QSet<int>> effects;
    for(const auto &rule:site.spaceChanges)if(rule.taskId && ids.value(rule.taskId).startsWith("EV"))
        effects[{rule.spaceId,rule.flag}].insert(rule.taskId);
    for(const auto &rule:site.spaceRequirements)
        for(int event:effects.value({rule.spaceId,rule.flag}))gates[rule.taskId].insert(ids.value(event));
    QMap<int,QSet<int>> deliveryEvents;
    for(const auto &entry:site.stock)if(entry.kind==StockKind::Expected && entry.taskId)
        deliveryEvents[entry.materialId].insert(entry.taskId);
    auto classify=[&](const Activity &a){
        const int id=a.id;
        QSet<QString> links{"time"},binding,blocked;
        auto use=[&](QString key,QString object){
            links.insert(key);
            if(!object.isEmpty())coverage[key].used.insert(object);
        };
        auto time=[&](QString key){coverage["time"].objects.insert(key);use("time",key);};
        time("calendar");
        if(input.options.statusDate.isValid())time("data_date");
        if(a.earliestStart.isValid())time(ids[id]+".earliest");
        if(a.execution.resumeAt.isValid())time(ids[id]+".resume");
        if(a.needsSharedCrew())use("crew",resources.value(result.crewAssignments.value(id)));
        for(const auto &q:a.requirements)use(resourceFamily(resources.value(q.resourceId)),resources.value(q.resourceId));
        for(const auto &r:a.resources){
            use(resourceFamily(resources.value(r.id)),resources.value(r.id));
            for(auto event:{r.activationEventId,r.deactivationEventId,r.releaseEventId})if(event)use("event",ids.value(*event));
        }
        for(QJsonValue rule:spaceRules.value(id))use("space",rule["space_id"].toString());
        for(const auto &gate:gates.value(id))use("event",gate);
        const auto stock=usage.value(id);
        for(auto [mid,u]:stock.asKeyValueRange())if(u.demand>0){
            use("material","M"+QString::number(mid));
            for(int ev:deliveryEvents.value(mid))use("event",ids.value(ev));
        }
        auto evidence=[&](const ScheduleConflict &c,QSet<QString> &dest){
            if(c.materialId)dest.insert("material");
            if(c.spaceId)dest.insert("space");
            if(c.resourceId && !c.spaceId)dest.insert(resourceFamily(resources.value(c.resourceId)));
            if(c.code=="NO_SKILLED_CREW" || c.code.startsWith("CREW_"))dest.insert("crew");
            if(c.eventId){use("event",ids.value(c.eventId));dest.insert("event");}
            for(int other:c.blockers)if(ids.value(other).startsWith("EV")){
                use("event",ids.value(other));dest.insert("event");
            }
            if(c.code=="WORK_CALENDAR" || c.code=="DATA_DATE" || c.code=="EARLIEST_START" || c.code=="RESUME" ||
               c.code=="RESUME_UNKNOWN" || c.code=="PROJECT_START")dest.insert("time");
        };
        bool unknown=false;
        for(const auto &c:result.causes.value(id)){
            if(c.code=="DRIVER_UNKNOWN")unknown=true;
            else if(c.binding)evidence(c,binding);
        }
        for(const auto &c:result.conflicts.value(id))evidence(c,blocked);
        Object states;
        for(const auto &key:families){
            auto &stats=coverage[key];
            bool linked=links.contains(key) || binding.contains(key) || blocked.contains(key);
            if(linked)++stats.linked;
            if(binding.contains(key))++stats.binding;
            if(blocked.contains(key))++stats.blocked;
            states[key]=blocked.contains(key)?"blocked":binding.contains(key)?"binding":
                linked?(unknown?"unknown":"linked"):stats.objects.empty()?"absent":"unlinked";
        }
        return states;
    };
    int events=0,activities=0,shared=0,linked=0,generated=0,materialTasks=0;
    for(const auto &d:m.dependencies)if(d.templateRelationId || d.workTemplateStepRelationId)++generated;
    Array tasks,pending,impossible,violations,history;
    QMap<int,const Activity *> orderedTasks;
    for(const auto &a:m.tasks)orderedTasks[a.id]=&a;
    for(auto task:orderedTasks){
        const auto &a=*task;
        int id=a.id;
        bool event=a.type==ActivityType::Milestone,summary=parents.contains(id);
        if(result.pendingTaskIds.contains(id))pending.append(ids[id]);
        if(result.impossible.contains(id))impossible.append(ids[id]);
        if(event)++events;
        else if(!summary){
            ++activities;
            if(a.needsSharedCrew())++shared;
            const auto entries=usage.value(id);
            if(std::any_of(entries.cbegin(),entries.cend(),[](const auto &u){return u.demand>0;}))++materialTasks;
            if(!a.resources.empty() || !a.requirements.empty())++linked;
        }
        Object scope;
        if(!event && !summary)scope=classify(a);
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
        Array materials;
        const auto balances=usage.value(id);
        for(auto [mid,u]:balances.asKeyValueRange())
            materials.append(Object{{"material_id","M"+QString::number(mid)},{"unit",u.unit},{"demand",u.demand},
                {"consumed",u.consumed},{"remaining",std::max(0.,u.demand-u.consumed)}});
        if(const auto *taskInput=definitions.value(id)){
            Array alternatives;
            const bool truncated=result.search.droppedConflicts || result.attemptedMethods.size()<result.candidates;
            for(auto [method,v]:taskInput->methods.asKeyValueRange()){
                int attempts=0;
                QDateTime earliest;
                bool blocked=false;
                for(auto [candidate,assignment]:result.attemptedMethods.asKeyValueRange()){
                    if(assignment.value(id)!=method)continue;
                    ++attempts;
                    const auto finish=result.candidateFinishes.value(candidate);
                    if(finish.isValid() && (!earliest.isValid() || finish<earliest))earliest=finish;
                    if(result.search.attempts.value(candidate).contains(id))blocked=true;
                }
                QString state;
                if(taskInput->actualMethod)state=taskInput->actualMethod==method?"actual":"excluded_by_actual";
                else if(taskInput->selection.policy==ModePolicy::Locked && taskInput->selection.method!=method)state="excluded_by_lock";
                else if(result.methods.value(id)==method)state="selected";
                else if(!attempts)state=truncated?"unrecorded":"untried";
                else if(earliest.isValid() && result.isComplete() && earliest>result.objectives.finish)state="later_project_finish";
                else if(!earliest.isValid() && blocked)state="conflict_observed";
                else state="tried";
                Object entry{{"method","XM"+QString::number(method)},{"name",v.name},{"state",state},{"recorded_attempts",attempts}};
                if(earliest.isValid())entry["earliest_project_finish"]=when(earliest);
                alternatives.append(entry);
            }
            row["method_alternatives"]=alternatives;
        }
        if(result.actualMethods.contains(id))row["actual_method"]="XM"+QString::number(result.actualMethods[id]);
        if(result.methods.contains(id)){
            row["method"]="XM"+QString::number(result.methods[id]);
            row["method_name"]=names[id];row["method_source"]=result.methodSources.value(id);
            row["effective_trade"]=a.trade;
            row["effective_minutes"]=number(forecastMinutes(a));
            if(a.production.mode==DurationMode::QuantityDriven){
                row["effective_productivity"]=a.production.unitsPerCrewHour;
                row["effective_efficiency"]=a.production.efficiency;
            }
        }
        row["scope"]=scope;
        row["materials"]=materials;
        row["space_requirements"]=spaceRules.value(id);
        row["manual_remaining_minutes"]=number(x.remainingDurationMinutes);
        if(a.previousDates){
            auto check=interval(*a.previousDates);
            const auto next=result.forecast.value(id);
            check["start_delta_ms"]=next.start.isValid()?Value(a.previousDates->start.msecsTo(next.start)):Value();
            check["finish_delta_ms"]=next.finish.isValid()?Value(a.previousDates->finish.msecsTo(next.finish)):Value();
            row["previous_plan"]=check;
        }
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
                links.append(Object{{"predecessor",ids[d.predecessor]},{"lag_days",d.lagDays},{"calendar",token(d.calendar)},{"category",d.category},
                    {"source",d.sourceType},{"generated",bool(d.templateRelationId || d.workTemplateStepRelationId)}});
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
    Array sessions;
    for(const auto &session:m.calendar.sessions)sessions.append(session.first.toString("HH:mm")+"-"+session.second.toString("HH:mm"));
    Object summary{{"sessions",sessions},{"generated_dependency_count",generated},{"material_activity_count",materialTasks},
        {"resource_leveling",token(input.options.resourceLevelingMode)},{"activity_count",activities},{"event_count",events},{"summary_count",int(parents.size())},
        {"material_count",int(m.site.materials.size())},{"space_rule_count",int(site.spaceRequirements.size())},
        {"shared_crew_activity_count",shared},{"resource_activity_count",linked},
        {"defined_resource_ids",Array::fromStringList(resources.values())},{"scheduled_leaf_count",v.scheduled},{"pending_leaf_count",pending.size()},
        {"forecast_finish",when(v.finish)},{"scheduled_subset_finish",when(v.subsetFinish)}};
    Object totals;
    for(auto [key,counts]:coverage.asKeyValueRange()){
        Object group{{"objects",int(counts.objects.size())},{"linked",counts.linked},{"binding",counts.binding},{"blocked",counts.blocked}};
        if(key!="crew"){
            auto unused=(counts.objects-counts.used).values();
            unused.sort();
            group["unused_ids"]=Array::fromStringList(unused);
        }
        totals[key]=group;
    }
    summary["scope"]=totals;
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
    if(info.droppedConflicts)search["dropped_conflicts"]=info.droppedConflicts;
    if(result.combinations){
        search["combinations"]=result.combinations;
        Array evidence;
        for(auto [candidate,assignment]:result.attemptedMethods.asKeyValueRange()){
            Object methods;
            for(auto [task,id]:assignment.asKeyValueRange())methods[ids.value(task)]="XM"+QString::number(id);
            Object entry{{"candidate",candidate},{"methods",methods}};
            if(result.candidatePending.contains(candidate))entry["pending"]=result.candidatePending[candidate];
            if(result.candidateFinishes.contains(candidate))entry["project_finish"]=when(result.candidateFinishes[candidate]);
            evidence.append(entry);
        }
        search["method_attempts"]=evidence;
    }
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
