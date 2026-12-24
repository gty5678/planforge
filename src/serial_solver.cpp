#include <queue>
#include "engine_profile.h"
#include "planforge/scheduler.h"
#include "planforge/resource_allocation.h"
#include "planforge/site_conditions.h"
#include <algorithm>
#include <functional>
#include <limits>
#include <stdexcept>
#include <tuple>
#include "engine_internal.h"

namespace pf::engine {
Compiled::Compiled(const ScheduleModel &normalized):model(normalized),site(compiledSite(model)){
    Phase phase(&Profile::compile);
    for(const auto &task:model.tasks){
        model.calendar.poll();
        byId[task.id]=task;
        if(task.parentId)children[*task.parentId].append(task.id);
        if(!model.availableResources)for(const auto &r:task.resources)resources.insert(r.id,r);
    }
    if(model.availableResources)for(const auto &r:*model.availableResources)resources.insert(r.id,r);
    for(int id:byId.keys())if(!children.contains(id)){
        leaves.insert(id);
        leafOrder.append(id);
        if(!site.stock.isEmpty())materialNeeds[id]=outstanding(site,id,&model.calendar);
    }
    for(const auto &d:model.dependencies){
        incoming[d.successor].append(d);
        outgoing[d.predecessor].append(d.successor);
    }
    for(const auto &need:site.spaceRequirements)spaceNeeds[need.taskId].append(need);
}
void summarizeWbs(const Compiled &graph,ScheduleResult &result){
    const auto &leaves=graph.leaves;
    const auto &children=graph.children;
    const auto &byId=graph.byId;
    const auto &tasks=graph.model.tasks;
    std::function<bool(int)> summarize=[&](int id) {
        if (result.dates.contains(id)) return true;
        if (leaves.contains(id)) return false;
        Span span; bool complete=true;
        for (int child:children[id]) {
            if(byId[child].execution.status==ExecutionStatus::Cancelled)continue;
            if (!summarize(child)) {complete=false;continue;}
            auto dates=result.dates[child];
            if (!span.start.isValid() || dates.start<span.start) span.start=dates.start;
            if (!span.finish.isValid() || dates.finish>span.finish) span.finish=dates.finish;
        }
        if (!complete || !span.start.isValid()) {result.reasons[id]=QStringLiteral("下级任务尚未全部具备排程条件");return false;}
        result.dates[id]=span;return true;
    };
    for (const auto &task:tasks) summarize(task.id);
    for (const auto &task:tasks) if (!result.dates.contains(task.id) && task.execution.status!=ExecutionStatus::Cancelled) {
        result.pending[task.id]=result.reasons.value(task.id);
        if (leaves.contains(task.id)) result.pendingTaskIds.insert(task.id);
    }
}
bool reachable(const Edges &edges,int start,int target,const WorkCalendar *control) {
    QVector<int> pending{start}; QSet<int> visited;
    while (!pending.isEmpty()) {
        if(control)control->poll();
        int id=pending.takeLast(); if (id==target) return true;
        if (visited.contains(id)) continue;
        visited.insert(id); pending+=edges.value(id);
    }
    return false;
}
namespace {
QString joined(const QSet<QString> &values) {
    auto list=values.values(); std::sort(list.begin(),list.end()); return list.join(QStringLiteral("、"));
}
struct History {Span dates; QSet<int> workfaces; std::optional<int> parent;};
struct Choice {QVector<ScheduleConflict> trace; ResourceSlot slot; int rank=0; double idle=0; int crewId=-1; QVector<Resource> resources;};

class SerialPass {
    const Compiled &graph;
    const ScheduleOptions &options;
    const Repair &repair;
    const QMap<int,Activity> &byId=graph.byId;
    const QMap<int,Resource> &resourcesById=graph.resources;
    const WorkCalendar &calendar=graph.model.calendar;
    const SiteConditions &site=graph.site;
    const QVector<int> &leafOrder=graph.leafOrder;
    const QVector<Resource> pool=resourcesById.values();
    const bool preserve=options.optimizationGoal==OptimizationGoal::Stable && options.resourceLevelingMode==ResourceLevelingMode::Delay;
    QMap<int,QVector<Dependency>> incoming=graph.incoming;
    Edges stableIncoming,availabilityIncoming;
    QSet<int> locked;
    QMap<int,int> priorCrew;
    QDateTime baseline,statusFloor;
    ScheduleResult result; Allocations allocations; QMap<int,QVector<History>> history;
    QMap<int,QSet<int>> retained;
    Edges unknownRelease;
    struct Hold {int owner,resource;double demand;QDateTime from;};
    QMap<int,QVector<Hold>> holds;

    QVector<int> buildOrder(const QVector<Dependency> &dependencies,bool groupContinuity){
        Phase phase(&Profile::order);
        auto outgoing=graph.outgoing;
        const auto &leaves=graph.leaves;
        QMap<int,int> indegree;
        QSet<QPair<int,int>> relationPairs,stablePairs;
        for(qsizetype i=graph.model.dependencies.size();i<dependencies.size();++i){
            const auto &d=dependencies[i];
            incoming[d.successor].append(d);
            outgoing[d.predecessor].append(d.successor);
        }
        for(int id:leafOrder){
            indegree[id]=incoming.value(id).size();
            for(const auto &d:incoming.value(id))relationPairs.insert({d.predecessor,id});
        }
        // Information ordering only. Never copy these hints into the FS constraints.
        auto hint=[&](int first,int second){
            calendar.poll();
            if(outgoing[first].contains(second) || reachable(outgoing,second,first,&calendar))return;
            outgoing[first].append(second);++indegree[second];
        };
        // Learn independent closing events before testing a space window. Opening
        // changes and supplies are evaluated from the ledger, then retried if absent.
        for(const auto &need:site.spaceRequirements)for(const auto &effect:site.spaceChanges){
            calendar.poll();
            if(effect.taskId && effect.spaceId==need.spaceId && effect.flag==need.flag && effect.value!=need.value && !repair.promote.contains(need.taskId))
                hint(effect.taskId,need.taskId);
        }
        for(int id:leafOrder){
            const auto &task=byId[id];
            auto gates=[&](const Resource &r){
                if(r.activationEventId)hint(*r.activationEventId,id);
                if(r.deactivationEventId)hint(*r.deactivationEventId,id);
            };
            if(task.needsSharedCrew())for(const auto &r:pool)
                if(r.type==ResourceType::Crew && r.enabled && r.skills.contains(task.trade))gates(r);
            for(const auto &r:task.resources){
                gates(r);
                if(r.activationEventId && !(task.execution.actualStart.isValid() && r.occupancy==OccupancyMode::StartPhase))
                    availabilityIncoming[id].append(*r.activationEventId);
                if(r.occupancy!=OccupancyMode::UntilReleaseEvent)continue;
                const int event=*r.releaseEventId;
                hint(event,id);
                for(int other:leafOrder)if(other!=id){
                    calendar.poll();
                    for(const auto &d:byId[other].resources)if(d.id==r.id){
                        hint(id,other);hint(event,other);
                    }
                }
            }
        }
        for(const auto &need:site.spaceRequirements)for(const auto &change:site.spaceChanges){
            calendar.poll();
            if(change.taskId && change.spaceId==need.spaceId && change.flag==need.flag && change.value==need.value &&
                reachable(outgoing,need.taskId,change.taskId,&calendar))locked.insert(need.taskId);
        }
        QMap<int,QVector<std::tuple<QDateTime,QDateTime,int>>> priorResourceTasks;
        for (int id:leafOrder) {
            const auto &task=byId[id];
            if(task.needsSharedCrew() && task.previousCrewId)priorCrew[id]=*task.previousCrewId;
            if(!task.previousDates)continue;
            QSet<int> resourceIds;
            if (preserve) for (const auto &r:taskResources(task)) if (r.capacity<=1 && r.demand>0) resourceIds.insert(r.id);
            if (task.needsSharedCrew() && task.previousCrewId && resourcesById.contains(*task.previousCrewId)) {
                const auto &crew=resourcesById[*task.previousCrewId];
                if (crew.type==ResourceType::Crew && crew.enabled && crew.skills.contains(task.trade)) {
                    priorCrew[id]=crew.id;
                    if (preserve && crew.capacity<=1 && crew.dailyCapacity.isEmpty()) resourceIds.insert(crew.id);
                }
            }
            for (int resource:resourceIds) priorResourceTasks[resource].append({task.previousDates->start,task.previousDates->finish,id});
        }
        for (auto list:priorResourceTasks) {
            std::sort(list.begin(),list.end());
            for (qsizetype i=1;i<list.size();++i) {
                int pred=std::get<2>(list[i-1]),succ=std::get<2>(list[i]); auto pair=qMakePair(pred,succ);
                if (pred==succ || relationPairs.contains(pair) || stablePairs.contains(pair) || reachable(outgoing,succ,pred,&calendar)) continue;
                stablePairs.insert(pair); stableIncoming[succ].append(pred); outgoing[pred].append(succ); ++indegree[succ];
            }
        }
        // Known external events consume no capacity. Resolve them before choosing
        // between a later fixed delivery and an earlier event-backed delivery.
        QVector<int> queue,order;
        std::optional<int> activeGroup;
        auto priority=[&](int id){
            const auto &t=byId[id];
            const bool external=t.eventStatus==EventStatus::Occurred || t.eventStatus==EventStatus::Planned;
            const bool continues=activeGroup && t.needsSharedCrew() && location(t)==activeGroup;
            return std::tuple(!continues,!t.execution.actualStart.isValid(),!external,
                              repair.rule==ReadyRule::Neighborhood?0:-repair.promote.lastIndexOf(id),repair.rank.value(id),-qint64(t.priority),t.sortOrder,id);
        };
        const bool dynamic=options.optimizationGoal==OptimizationGoal::Continuity && groupContinuity;
        using Key=decltype(priority(0));
        std::priority_queue<Key,std::vector<Key>,std::greater<>> ready;
        auto push=[&](int id){
            if(dynamic)queue.append(id);
            else ready.push(priority(id));
        };
        for(auto it=indegree.cbegin();it!=indegree.cend();++it)if(!it.value())push(it.key());
        while(dynamic?!queue.isEmpty():!ready.empty()){
            calendar.poll();
            int id;
            if(dynamic){
                // activeGroup changes after a crew task, so re-rank all ready tasks.
                // A moved task may continue a group, but it must not cause
                // two untouched ready tasks to swap their incumbent ranks.
                qsizetype first=-1,kept=-1;
                for(qsizetype i=0;i<queue.size();++i){
                    if(i && i%128==0)calendar.poll();
                    if(repair.rule==ReadyRule::Neighborhood && !repair.moved.contains(queue[i])){
                        if(kept<0 || repair.rank.value(queue[i])<repair.rank.value(queue[kept]))kept=i;
                    }else if(first<0 || priority(queue[i])<priority(queue[first]))first=i;
                }
                if(first<0 || (kept>=0 && priority(queue[kept])<priority(queue[first])))first=kept;
                id=queue.takeAt(first);
                if(byId[id].needsSharedCrew() && location(byId[id]))activeGroup=location(byId[id]);
            }else{
                id=std::get<7>(ready.top());
                ready.pop();
            }
            order.append(id);
            for(int succ:outgoing[id])if(--indegree[succ]==0)push(succ);
        }
        if (order.size()!=leaves.size()) throw std::invalid_argument("任务关系中存在循环");
        return order;
    }
    void record(int id,const Span &dates,const QVector<Resource> &resources,int crewId,const std::optional<QVector<Span>> &productive=std::nullopt) {
        result.dates[id]=dates; QSet<int> workfaces;
        if(productive)result.productiveIntervals[id]=*productive;
        for (const auto &r:resources) {
            auto work=productive.value_or(QVector<Span>{});
            auto occupied=occupancyIntervals(r,dates,work,byId[id].execution.actualStart.isValid()?statusFloor:QDateTime());
            result.occupancy[id][r.id]=occupied;
            for(const auto &part:occupied)allocations[r.id].append({part.start,part.finish,r.demand,id,r.occupancy==OccupancyMode::ProductiveTime?QVector<Span>{part}:work});
            if (r.servesAsWorkface()) workfaces.insert(r.id);
        }
        if (crewId>=0) {result.crewAssignments[id]=crewId;history[crewId].append({dates,workfaces,byId[id].parentId});}
    }
    void openHold(int owner,int resource,double demand,QDateTime from){
        auto &provisional=allocations[resource];
        provisional.removeIf([&](const Allocation &a){return a.taskId==owner && a.start==from;});
        provisional.append({from,openHoldEnd(),demand,owner,{},true});
    }
    void resolve(int event){
            const auto release=result.dates.value(event).finish;
            for(const auto &hold:holds.take(event)){
                const auto from=hold.from;
                auto &provisional=allocations[hold.resource];
                provisional.removeIf([&](const Allocation &a){return a.taskId==hold.owner && a.start==from && a.open;});
                if(!release.isValid() || release<=from)continue;
                result.occupancy[hold.owner][hold.resource]={{from,release}};
                allocations[hold.resource].append({from,release,hold.demand,hold.owner,{}});
            }
    }
    void initialize(){
        // Keep the raw project origin for elapsed work; working-calendar tasks are aligned later.
        baseline=graph.model.projectStart;
        if (options.statusDate.isValid()) {statusFloor=civil(options.statusDate,calendar.sessions.first().first);baseline=std::max(baseline,statusFloor);}
        for(int id:leafOrder){
            const auto &facts=byId[id].execution;
            if(facts.status!=ExecutionStatus::Unknown)result.actuals[id]=facts;
            if(facts.status!=ExecutionStatus::Cancelled)for(const auto &resource:byId[id].resources){
                if(resource.occupancy!=OccupancyMode::UntilReleaseEvent)continue;
                const auto event=byId.value(resource.releaseEventId.value_or(-1));
                if(repair.unresolved.contains(id) || event.eventStatus==EventStatus::Pending)unknownRelease[resource.id].append(*resource.releaseEventId);
            }
            if(facts.status==ExecutionStatus::Suspended || facts.status==ExecutionStatus::InProgress)
                for(const auto &resource:taskResources(byId[id]))if(resource.type!=ResourceType::Crew && resource.demand>0 &&
                    (resource.occupancy==OccupancyMode::FullActivitySpan || resource.occupancy==OccupancyMode::UntilReleaseEvent))retained[resource.id].insert(id);
            for(auto it=facts.actualOccupancy.cbegin();it!=facts.actualOccupancy.cend();++it)
                for(const auto &part:it.value())allocations[it.key()].append({part.start,part.finish,facts.actualDemand.value(it.key(),1),id,{part}});
            if(facts.actualCrewId)for(const auto &part:facts.actualWorkIntervals)
                allocations[*facts.actualCrewId].append({part.start,part.finish,1,id,{part}});
        }
    }
    std::optional<Choice> choose(const Activity &task,const QVector<Resource> &selectedResources,
                                 QDateTime logicalStart,const QMap<int,double> &needs){
        const int id=task.id;
        const auto &facts=task.execution;
        QVector<Resource> fixed; QSet<int> workfaces,predecessorCrews;
        for (const auto &r:selectedResources) if (r.type!=ResourceType::Crew) {fixed.append(r);if(r.servesAsWorkface()) workfaces.insert(r.id);}
        for (const auto &d:incoming[id]) if (result.crewAssignments.contains(d.predecessor) && byId[d.predecessor].trade==task.trade) predecessorCrews.insert(result.crewAssignments[d.predecessor]);
        QVector<std::optional<Resource>> candidates{std::nullopt};
        if (task.needsSharedCrew()) {
            candidates.clear();
            for (const auto &r:pool) if (r.type==ResourceType::Crew && r.enabled && r.skills.contains(task.trade)) candidates.append(r);
            if (candidates.isEmpty()) {result.conflicts[id].append({"NO_SKILLED_CREW",0,{},{}});result.reasons[id]=QStringLiteral("没有具备“")+task.trade+QStringLiteral("”能力的可用班组，暂不排程");return {};}
        }
        QVector<Choice> choices;
        QString shortage;
        QVector<ScheduleConflict> materials;
        logicalStart=materialOpening(site,result,needs,logicalStart,statusFloor,shortage,&calendar,&materials);
        calendar.poll(logicalStart.date());
        if(!logicalStart.isValid()){
            result.conflicts[id].append(materials.last());
            result.reasons[id]=shortage;return {};
        }
        QString blockedSpace;
        QSet<QString> capacityExceeded;
        for (const auto &crew:candidates) {
            calendar.poll();
            if(crew && repair.avoidCrew.value(id,-1)==crew->id)continue;
            Choice choice;choice.resources=fixed;choice.trace=materials;
            if (crew) {choice.resources.append(*crew);choice.resources.last().occupancy=task.crewOccupancy;choice.crewId=crew->id;}
            auto earliest=logicalStart;
            if(crew && crew->availableFrom.isValid())earliest=std::max(earliest,civil(crew->availableFrom,QTime(0,0)));
            if(crew && crew->activationEventId){
                if(!result.dates.contains(*crew->activationEventId)){
                    result.conflicts[id].append({"ACTIVATION_PENDING",crew->id,{*crew->activationEventId},{}});
                    continue;
                }
                earliest=std::max(earliest,result.dates[*crew->activationEventId].finish);
            }
            if(crew && earliest>logicalStart){
                ScheduleConflict gate{"RESOURCE_AVAILABLE",crew->id,{},{}};
                gate.readyAt=gate.releaseAt=earliest;
                if(crew->activationEventId && earliest==result.dates.value(*crew->activationEventId).finish){
                    gate.code="ACTIVATION";gate.blockers.append(*crew->activationEventId);
                }
                choice.trace.append(gate);
            }
            blockedSpace.clear();
            while(true){
                choice.slot=earliestResourceSlot(calendar,task,earliest,choice.resources,allocations,options);
                if(choice.slot.unavailable || !choice.slot.capacityExceeded.isEmpty())break;
                choice.trace+=choice.slot.conflicts;
                choice.trace+=choice.slot.conditions;
                if(!graph.spaceNeeds.contains(id))break;
                QString reason;
                auto opening=spaceOpening(site,id,choice.slot.dates,result,reason,&calendar,&choice.trace);
                if(opening==choice.slot.dates.start)break;
                if(!opening.isValid()){blockedSpace=reason;break;}
                earliest=opening;
            }
            result.conflicts[id]+=choice.slot.conflicts;
            if(choice.slot.unavailable)continue;
            if(!blockedSpace.isEmpty()){
                result.conflicts[id].append(choice.trace.last());
                continue;
            }
            if (!choice.slot.capacityExceeded.isEmpty()) {
                capacityExceeded.unite(choice.slot.capacityExceeded);
                continue;
            }
            bool outside=false;
            for(const auto &r:choice.resources){
                const auto dates=choice.slot.dates;
                const auto retainedFrom=facts.actualStart.isValid()?statusFloor:QDateTime();
                const auto occupied=occupancyIntervals(r,dates,choice.slot.productiveIntervals,retainedFrom);
                if(r.occupancy==OccupancyMode::UntilReleaseEvent && r.releaseAt<dates.finish){
                    result.conflicts[id].append({"RELEASE_TOO_EARLY",r.id,{*r.releaseEventId},dates});outside=true;
                }
                for(const auto &part:occupied){
                    bool closed=false;QDateTime end;
                    if(r.availableUntil.isValid())end=civil(r.availableUntil.addDays(1),QTime(0,0));
                    if(r.deactivationEventId){
                        int event=*r.deactivationEventId;
                        auto close=result.dates.value(event).start;
                        if(!close.isValid() && byId[event].eventStatus==EventStatus::Planned)close=byId[event].eventTime;
                        if(close.isValid() && (!end.isValid() || close<end))end=close;
                        if(!close.isValid() && byId[event].eventStatus==EventStatus::Pending)closed=true;
                    }
                    if(closed || (end.isValid() && part.finish>end)){
                        outside=true;
                        ScheduleConflict c{"RESOURCE_WINDOW",r.id,{}, {dates.start,end}};
                        if(r.deactivationEventId)c.eventId=*r.deactivationEventId;
                        result.conflicts[id].append(c);
                        break;
                    }
                }
            }
            if(outside)continue;
            if (crew) {
                const History *last=nullptr;
                for (const auto &entry:history[crew->id]) if (entry.dates.finish<=choice.slot.dates.start && (!last || entry.dates.finish>last->dates.finish)) last=&entry;
                if (predecessorCrews.contains(crew->id)) choice.rank=0;
                else if (last && !(workfaces & last->workfaces).isEmpty()) choice.rank=1;
                else if (last && task.parentId && task.parentId==last->parent) choice.rank=2;
                else choice.rank=3;
                choice.idle=last?last->dates.finish.secsTo(choice.slot.dates.start):std::numeric_limits<double>::infinity();
            }
            choices.append(choice);
        }
        if (choices.isEmpty()) {
            if(!blockedSpace.isEmpty()){result.reasons[id]=locked.contains(id)?"空间状态循环或自锁；"+blockedSpace:blockedSpace;return {};}
            // Only an unconditional fixed demand gap proves local impossibility.
            for(const auto &conflict:result.conflicts[id]){
                if(conflict.code!="DEMAND_EXCEEDS_CAPACITY")continue;
                if(std::any_of(fixed.cbegin(),fixed.cend(),[&](const auto &r){return r.id==conflict.resourceId;}))
                    result.impossible.insert(id);
            }
            if(std::any_of(result.conflicts[id].cbegin(),result.conflicts[id].cend(),[](const auto &c){return c.code=="CREW_CONTINUOUS_WINDOW";})){
                result.reasons[id]="连续任务无法装入班组工作时段";return {};
            }
            result.reasons[id]=capacityExceeded.isEmpty()
                ?QStringLiteral("在资源可用时段内未找到可行安排")
                :(result.impossible.contains(id)?QStringLiteral("资源需求超过容量（所有已知日期）："):QStringLiteral("资源可用容量不足："))+joined(capacityExceeded);
            return {};
        }
        auto key=[&](const Choice &c){
            auto dates=c.slot.dates;
            qint64 deviation=0;
            if(preserve && task.previousDates)
                deviation=qAbs(task.previousDates->start.msecsTo(dates.start))+qAbs(task.previousDates->finish.msecsTo(dates.finish));
            return std::tuple(repair.softAvoid.contains(id) && repair.softAvoid.value(id)==c.crewId,
                              options.optimizationGoal==OptimizationGoal::Continuity && c.rank!=0,
                              deviation,preserve && priorCrew.value(id,-1)!=c.crewId,
                              dates.start,dates.finish,c.rank,c.idle,c.crewId);
        };
        const auto &choice=*std::min_element(choices.begin(),choices.end(),[&](const Choice &a,const Choice &b){return key(a)<key(b);});
        return choice;
    }
    void schedule(int id){
        result.conflicts.remove(id);
        result.causes.remove(id);
        result.impossible.remove(id);
        auto task=byId[id];const auto &facts=task.execution;
        if(facts.status==ExecutionStatus::Completed){
            result.dates[id]={facts.actualStart,facts.actualFinish};result.productiveIntervals[id]={};
            for(const auto &resource:taskResources(task))if(resource.occupancy==OccupancyMode::UntilReleaseEvent && facts.actualOccupancy.contains(resource.id)){
                const auto release=result.dates.value(resource.releaseEventId.value_or(-1)).finish;
                auto from=statusFloor.isValid()?statusFloor:facts.actualFinish;
                if(!release.isValid()){
                    const auto amount=facts.actualDemand.value(resource.id,resource.demand);
                    holds[*resource.releaseEventId].append({id,resource.id,amount,from});
                    openHold(id,resource.id,amount,from);
                    continue;
                }
                if(release>from){
                    allocations[resource.id].append({from,release,facts.actualDemand.value(resource.id,resource.demand),id});
                    result.occupancy[id][resource.id]={{from,release}};
                }
            }
            result.reasons[id]="已实际完工";return;
        }
        if(facts.status==ExecutionStatus::Cancelled){result.reasons[id]="已取消，未解除的后继仍待排";return;}
        if(facts.status==ExecutionStatus::Suspended && !facts.resumeAt.isValid()){result.conflicts[id].append({"RESUME_UNKNOWN",0,{},{}});result.reasons[id]="暂停，复工条件未知";return;}
        if(facts.actualStart.isValid() && !statusFloor.isValid()){result.conflicts[id].append({"DATA_DATE_REQUIRED",0,{},{}});result.reasons[id]="请设置基准日以计算剩余工作";return;}
        const auto minutes=forecastMinutes(task);
        if(!minutes){result.conflicts[id].append({"REMAINING_UNKNOWN",0,{},{}});result.reasons[id]="缺少剩余工作估计或剩余量为零，请确认完工";return;}
        task.durationMinutes=*minutes;
        if (task.type==ActivityType::Milestone) {
            if (task.eventStatus==EventStatus::Pending) {result.conflicts[id].append({"EVENT_PENDING",0,{},{}});result.reasons[id]=QStringLiteral("外部事件尚未发生");return;}
            if (task.eventStatus==EventStatus::Occurred) {
                result.dates[id]={task.eventTime,task.eventTime};
                resolve(id);result.reasons[id]="按实际发生时间记录";return;
            }
        }
        QStringList disabled;bool spatialOnly=true;
        for (const auto &r:task.resources) if (r.type!=ResourceType::Crew && !r.enabled && !(facts.actualStart.isValid() && r.occupancy==OccupancyMode::StartPhase)){result.conflicts[id].append({"RESOURCE_DISABLED",r.id,{},{}});disabled.append(r.name);spatialOnly&=r.type==ResourceType::Access || r.type==ResourceType::Workface;}
        if (!disabled.isEmpty()) {result.reasons[id]=(spatialOnly?"所需作业面或路径已停用：":"所需资源已停用：")+disabled.join("、");return;}
        if(repair.unresolved.contains(id)){
            for(const auto &r:task.resources)if(r.occupancy==OccupancyMode::UntilReleaseEvent)
                result.conflicts[id].append({"UNRESOLVED_RELEASE",r.id,{*r.releaseEventId},{}});
            result.reasons[id]="释放事件未解析或资源自锁";return;
        }
        QVector<int> unavailable;
        for (const auto &d:incoming[id]) if (!result.dates.contains(d.predecessor)) unavailable.append(d.predecessor);
        for (int pred:availabilityIncoming[id]) if (!result.dates.contains(pred)) unavailable.append(pred);
        if (!unavailable.isEmpty()) {
            result.conflicts[id].append({"PREDECESSOR_PENDING",0,unavailable,{}});
            bool event=false;QStringList names;
            for (int pred:unavailable) {event|=byId[pred].type==ActivityType::Milestone;names.append(byId[pred].name);}
            result.reasons[id]=event?QStringLiteral("等待前置事件：")+names.join(QStringLiteral("、")):QStringLiteral("前置任务尚未具备排程条件");return;
        }
        QVector<QDateTime> constraints;
        if(facts.resumeAt.isValid())constraints.append(facts.resumeAt);
        if (statusFloor.isValid()) constraints.append(statusFloor);
        if (task.earliestStart.isValid()) constraints.append(task.type!=ActivityType::Milestone && usesWorkCalendar(task,calendar)?calendar.nextWorkTime(task.earliestStart):task.earliestStart);
        else if (incoming[id].isEmpty()) constraints.append(baseline);
        for (const auto &d:incoming[id]) {
            auto event=result.dates[d.predecessor].finish;
            event=d.calendar==LagCalendar::Workday?calendar.addMilliseconds(event,qRound64(d.lagDays*calendar.dailyMinutes()*60000)):event.addMSecs(qRound64(d.lagDays*86400000));
            constraints.append(usesWorkCalendar(task,calendar) && task.type!=ActivityType::Milestone?calendar.nextWorkTime(event):event);
        }
        auto selectedResources=taskResources(task);
        bool waitingRelease=false;
        for(auto &resource:selectedResources){
            if(resource.occupancy==OccupancyMode::StartPhase && facts.actualStart.isValid())continue;
            if(resource.activationEventId)resource.activationAt=result.dates.value(*resource.activationEventId).finish;
            if(resource.occupancy==OccupancyMode::UntilReleaseEvent){
                resource.releaseAt=result.dates.value(*resource.releaseEventId).finish;
                // Tentatively allocate through work completion. The open tail is
                // guarded by holds until the downstream event gets a date.
                if(!resource.releaseAt.isValid())resource.occupancy=OccupancyMode::FullActivitySpan;
            }
            if(unknownRelease.contains(resource.id)){
                result.conflicts[id].append({"RELEASE_PENDING",resource.id,unknownRelease.value(resource.id),{}});
                waitingRelease=true;
            }
            double open=resource.demand;
            QVector<int> owners;
            for(const auto &list:std::as_const(holds))for(auto h:list)if(h.resource==resource.id){
                open+=h.demand;owners.append(h.owner);
            }
            double maximumCapacity=resource.capacity;
            for(int overrideCapacity:resource.dailyCapacity)
                maximumCapacity=std::max(maximumCapacity,double(overrideCapacity));
            if(!owners.isEmpty() && open>maximumCapacity+1e-9){
                result.conflicts[id].append({"OPEN_HOLD",resource.id,owners,{}});
                waitingRelease=true;
            }
        }
        if(waitingRelease){result.reasons[id]="等待共享资源释放事件确认";return;}
        bool held=false;
        for(const auto &resource:selectedResources)if(resource.demand>0){
            auto owners=retained.value(resource.id).values();
            std::sort(owners.begin(),owners.end());
            for(int owner:owners)if(owner!=id && !result.dates.contains(owner)){
                held=true;
                result.conflicts[id].append({"RETAINED_RESOURCE",resource.id,{owner},{}});
            }
        }
        if(held){result.reasons[id]="在施或暂停任务持续占用，尚未确定释放";return;}
        auto logicalStart=constraints.isEmpty()?baseline:*std::max_element(constraints.begin(),constraints.end());
        calendar.poll(logicalStart.date());
        if(task.eventStatus==EventStatus::Planned){
            if(task.eventTime<statusFloor || ((task.earliestStart.isValid() || !incoming[id].isEmpty()) && task.eventTime<logicalStart)){
                result.conflicts[id].append({"PLANNED_BEFORE_BOUND",0,{},{task.eventTime,logicalStart}});
                result.reasons[id]="外部预计时间早于前置条件或基准日，请确认";return;
            }
            calendar.poll(task.eventTime.date());
            result.dates[id]={task.eventTime,task.eventTime};resolve(id);result.reasons[id]="按预计发生时间安排";return;
        }
        const auto needs=graph.materialNeeds.value(id);
        const auto selection=choose(task,selectedResources,logicalStart,needs);
        if(!selection)return;
        const auto &choice=*selection;
        result.remainingMinutes[id]=*minutes;
        if(!choice.trace.isEmpty())result.causes[id]+=choice.trace;
        record(id,choice.slot.dates,choice.resources,choice.crewId,choice.slot.productiveIntervals);
        result.conflicts.remove(id);
        for(const auto &r:taskResources(task))if(r.occupancy==OccupancyMode::UntilReleaseEvent && !result.dates.contains(*r.releaseEventId)){
            auto from=facts.actualStart.isValid()?statusFloor:choice.slot.dates.start;
            holds[*r.releaseEventId].append({id,r.id,r.demand,from});
            openHold(id,r.id,r.demand,from);
        }
        resolve(id);
        QStringList reasons;
        if(!needs.isEmpty()){
            result.reservations[id]=needs;
            reasons<<"开始一次性预留剩余材料（预计到货仅作预测，见时间线）";
        }
        if(usesProduction(task.production.mode))reasons<<QString("%1：%2 有效分钟").arg(facts.remainingDurationMinutes?"人工剩余覆盖":task.production.mode==DurationMode::Estimate?"综合产量估算":"单班组产量预测").arg(*minutes);
        if (choice.crewId>=0) {QString name;for(const auto &r:choice.resources) if(r.id==choice.crewId)name=r.name;reasons.append(QStringLiteral("系统分配班组：")+name);}
        if (!choice.slot.calendarDelayed.isEmpty()) reasons.append(QStringLiteral("受资源日历影响：")+joined(choice.slot.calendarDelayed));
        const bool keptOrder=std::any_of(stableIncoming[id].cbegin(),stableIncoming[id].cend(),[&](int prior){
            return result.dates.contains(prior) && result.dates[prior].finish<=choice.slot.dates.start;
        });
        if (keptOrder) reasons.append(QStringLiteral("沿用上次资源排程顺序"));
        if (!choice.slot.overloaded.isEmpty()) reasons.append(QStringLiteral("允许资源超负荷：")+joined(choice.slot.overloaded));
        if (!keptOrder && !choice.slot.delayed.isEmpty()) reasons.append(QStringLiteral("等待资源可用：")+joined(choice.slot.delayed));
        if (reasons.isEmpty()) {
            if (!incoming[id].isEmpty()) {
                const QMap<QString,QString> categories{{"process","工艺"},{"material","材料"},{"drawing","图纸"},{"inspection","验收"},{"handover","移交"},{"legal","手续/法规"},{"logistics","物流"}};
                QSet<QString> names;for (const auto &d:incoming[id]) names.insert(categories.value(d.category,QStringLiteral("其他")));
                reasons.append(QStringLiteral("由")+joined(names)+QStringLiteral("约束控制"));
            } else reasons.append(task.earliestStart.isValid()?QStringLiteral("由最早开始日期控制"):QStringLiteral("按计划起始日期安排"));
        }
        result.reasons[id]=reasons.join(QStringLiteral("；"));
    }
public:
    SerialPass(const Compiled &g,const ScheduleOptions &o,const Repair &r):graph(g),options(o),repair(r){}
    ScheduleResult run(const QVector<Dependency> &links,bool grouped,QVector<int> *decoded){
        if(byId.isEmpty())return {};
        const auto order=buildOrder(links,grouped);
        if(decoded)*decoded=order;
        initialize();
        // A ledger entry or a space effect may become known later in the pass.
        // Retry only undated tasks, and only while at least one new date was committed.
        qsizetype before;
        do {
          if(profile)++profile->passes;
          before=result.dates.size();
          for (int id:order) {
            calendar.poll();
            if(result.dates.contains(id))continue;
            schedule(id);
            if(!result.dates.contains(id))result.causes.remove(id);
          }
        }while(result.dates.size()>before && result.dates.size()<leafOrder.size());
        for(auto [event,list]:holds.asKeyValueRange())for(auto h:list)
            result.conflicts[h.owner].append({"UNRESOLVED_RELEASE",h.resource,{event},{}});
        for(int id:leafOrder){
            const auto &task=byId[id];
            if(statusFloor.isValid() && task.type!=ActivityType::Milestone && task.execution.status==ExecutionStatus::Unknown)
                result.reasons[id].prepend("实绩未知，按未开工预测；");
            if(task.execution.actualStart.isValid() && task.execution.status!=ExecutionStatus::Completed && result.dates.contains(id))
                result.reasons[id].prepend("剩余工作预测；");
            if(!result.dates.contains(id) && task.execution.status!=ExecutionStatus::Cancelled && result.conflicts.value(id).isEmpty())
                result.conflicts[id].append({"CONDITION_UNRESOLVED",0,{},{}});
            if(result.dates.contains(id) && task.execution.status!=ExecutionStatus::Completed && task.eventStatus!=EventStatus::Occurred)
                result.forecast[id]=result.dates[id];
        }
        summarizeWbs(graph,result);
        return std::move(result);
    }
};
}
ScheduleResult serial(const Compiled &graph,const QVector<Dependency> &links,const ScheduleOptions &o,bool grouped,const Repair &repair,QVector<int> *decoded){
    return SerialPass(graph,o,repair).run(links,grouped,decoded);
}
}
