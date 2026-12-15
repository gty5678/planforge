#include "planforge/scheduler.h"
#include "planforge/resource_allocation.h"
#include "planforge/site_conditions.h"
#include <algorithm>
#include <QElapsedTimer>
#include <functional>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace {
using namespace pf;
using Edges=QMap<int,QVector<int>>;
struct CancelledCalculation {};
struct Limit {QString reason;};
void checkCancellation(const ScheduleOptions &options){
    if(options.cancelRequested && options.cancelRequested->load())throw CancelledCalculation{};
}
bool reachable(const Edges &edges,int start,int target) {
    QVector<int> pending{start}; QSet<int> visited;
    while (!pending.isEmpty()) {
        int id=pending.takeLast(); if (id==target) return true;
        if (visited.contains(id)) continue;
        visited.insert(id); pending+=edges.value(id);
    }
    return false;
}
QString joined(const QSet<QString> &values) {
    auto list=values.values(); std::sort(list.begin(),list.end()); return list.join(QStringLiteral("、"));
}
struct Repair {
    QVector<int> promote;
    QMap<int,int> avoidCrew;
    QSet<int> unresolved;
};
struct History {Span dates; QSet<int> workfaces; std::optional<int> parent;};
struct Choice {ResourceSlot slot; int rank=0; double idle=0; int crewId=-1; QVector<Resource> resources;};
ScheduleResult calculateBase(const QVector<Activity> &tasks,const QVector<Dependency> &dependencies,QDateTime projectStart,
    const WorkCalendar &calendar,const std::optional<QVector<Resource>> &availableResources,const SiteConditions &site,const ScheduleOptions &options,bool groupContinuity,const Repair &repair) {
    if (tasks.isEmpty()) return {};
    QMap<int,Activity> byId;
    Edges children;
    QSet<int> leaves;
    for(const auto &task:tasks){
        byId[task.id]=task;
        if(task.parentId)children[*task.parentId].append(task.id);
    }
    for(const auto &task:tasks)if(!children.contains(task.id))leaves.insert(task.id);
    QMap<int,Resource> resourcesById;
    if(availableResources)for(const auto &r:*availableResources)resourcesById.insert(r.id,r);
    else for(const auto &task:tasks)for(const auto &r:task.resources)resourcesById.insert(r.id,r);
    const auto pool=resourcesById.values();
    const bool preserve=options.optimizationGoal==OptimizationGoal::Stable && options.resourceLevelingMode==ResourceLevelingMode::Delay;
    QMap<int,QVector<Dependency>> incoming; Edges outgoing,stableIncoming,availabilityIncoming;
    QMap<int,int> indegree; for (int id:leaves) indegree[id]=0;
    QSet<QPair<int,int>> relationPairs,stablePairs;
    for(const auto &d:dependencies){
        incoming[d.successor].append(d);outgoing[d.predecessor].append(d.successor);
        ++indegree[d.successor];relationPairs.insert({d.predecessor,d.successor});
    }
    auto leafOrder=leaves.values();std::sort(leafOrder.begin(),leafOrder.end());
    // Information ordering only. Never copy these hints into the FS constraints.
    auto hint=[&](int first,int second){
        calendar.poll();
        if(outgoing[first].contains(second) || reachable(outgoing,second,first))return;
        outgoing[first].append(second);++indegree[second];
    };
    // Learn independent closing events before testing a space window. Opening
    // changes and supplies are evaluated from the ledger, then retried if absent.
    for(const auto &need:site.spaceRequirements)for(const auto &effect:site.spaceChanges){
        calendar.poll();
        if(effect.taskId && effect.spaceId==need.spaceId && effect.flag==need.flag && effect.value!=need.value && !repair.promote.contains(need.taskId))
            hint(effect.taskId,need.taskId);
    }
    QSet<int> locked;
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
            reachable(outgoing,need.taskId,change.taskId))locked.insert(need.taskId);
    }
    QMap<int,QVector<std::tuple<QDateTime,QDateTime,int>>> priorResourceTasks;
    QMap<int,int> priorCrew;
    for (int id:leafOrder) {
        const auto &task=byId[id]; if (!task.previousDates) continue;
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
            if (pred==succ || relationPairs.contains(pair) || stablePairs.contains(pair) || reachable(outgoing,succ,pred)) continue;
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
        const bool continues=activeGroup && t.needsSharedCrew() && t.parentId==activeGroup;
        return std::tuple(!continues,!t.execution.actualStart.isValid(),!external,
                          -repair.promote.lastIndexOf(id),-qint64(t.priority),t.sortOrder,id);
    };
    for(auto it=indegree.cbegin();it!=indegree.cend();++it)if(!it.value())queue.append(it.key());
    while(!queue.isEmpty()){
        calendar.poll();
        // One deterministic scan per ready set, independent of std::sort's
        // implementation and comparator count.
        qsizetype first=0;
        for(qsizetype i=1;i<queue.size();++i){
            if(i%128==0)calendar.poll();
            if(priority(queue[i])<priority(queue[first]))first=i;
        }
        const int id=queue.takeAt(first);order.append(id);
        if(options.optimizationGoal==OptimizationGoal::Continuity && groupContinuity && byId[id].needsSharedCrew() && byId[id].parentId)
            activeGroup=byId[id].parentId;
        for(int succ:outgoing[id])if(--indegree[succ]==0)queue.append(succ);
    }
    if (order.size()!=leaves.size()) throw std::invalid_argument("任务关系中存在循环");
    auto baseline=calendar.nextWorkTime(projectStart);
    QDateTime statusFloor;
    if (options.statusDate.isValid()) {statusFloor=civil(options.statusDate,calendar.sessions.first().first);baseline=std::max(baseline,statusFloor);}
    ScheduleResult result; Allocations allocations; QMap<int,QVector<History>> history;
    auto record=[&](int id,const Span &dates,const QVector<Resource> &resources,int crewId,const std::optional<QVector<Span>> &productive=std::nullopt) {
        result.dates[id]=dates; QSet<int> workfaces;
        if(productive)result.productiveIntervals[id]=*productive;
        for (const auto &r:resources) {
            auto work=productive.value_or(QVector<Span>{});
            auto occupied=occupancyIntervals(r,dates,work,byId[id].execution.actualStart.isValid()?statusFloor:QDateTime());
            result.occupancy[id][r.id]=occupied;
            for(const auto &part:occupied)allocations[r.id].append({part.start,part.finish,r.demand,id,r.occupancy==OccupancyMode::ProductiveTime?QVector<Span>{part}:work});
            if (r.type==ResourceType::Workface) workfaces.insert(r.id);
        }
        if (crewId>=0) {result.crewAssignments[id]=crewId;history[crewId].append({dates,workfaces,byId[id].parentId});}
    };
    QMap<int,QSet<int>> retained;
    QSet<int> unknownRelease;
    struct Hold {int owner,resource;double demand;QDateTime from;};
    QMap<int,QVector<Hold>> holds;
    auto resolve=[&](int event){
        const auto release=result.dates.value(event).finish;
        for(const auto &hold:holds.take(event)){
            const auto from=hold.from;
            if(release<=from)continue;
            result.occupancy[hold.owner][hold.resource]={{from,release}};
            auto &provisional=allocations[hold.resource];
            provisional.removeIf([&](const Allocation &a){return a.taskId==hold.owner && a.start==from;});
            allocations[hold.resource].append({from,release,hold.demand,hold.owner,{}});
        }
    };
    for(int id:leafOrder){
        const auto &facts=byId[id].execution;
        if(facts.status!=ExecutionStatus::Unknown)result.actuals[id]=facts;
        if(facts.status!=ExecutionStatus::Cancelled)for(const auto &resource:byId[id].resources){
            if(resource.occupancy!=OccupancyMode::UntilReleaseEvent)continue;
            const auto event=byId.value(resource.releaseEventId.value_or(-1));
            if(repair.unresolved.contains(id) || event.eventStatus==EventStatus::Pending)unknownRelease.insert(resource.id);
        }
        if(facts.status==ExecutionStatus::Suspended || facts.status==ExecutionStatus::InProgress)
            for(const auto &resource:taskResources(byId[id]))if(resource.type!=ResourceType::Crew && resource.demand>0 &&
                (resource.occupancy==OccupancyMode::FullActivitySpan || resource.occupancy==OccupancyMode::UntilReleaseEvent))retained[resource.id].insert(id);
        for(auto it=facts.actualOccupancy.cbegin();it!=facts.actualOccupancy.cend();++it)
            for(const auto &part:it.value())allocations[it.key()].append({part.start,part.finish,facts.actualDemand.value(it.key(),1),id,{part}});
        if(facts.actualCrewId)for(const auto &part:facts.actualWorkIntervals)
            allocations[*facts.actualCrewId].append({part.start,part.finish,1,id,{part}});
    }
    // A ledger entry or a space effect may become known later in the pass.
    // Retry only undated tasks, and only while at least one new date was committed.
    qsizetype before;
    do {
      before=result.dates.size();
      for (int id:order) {
        calendar.poll();
        if(result.dates.contains(id))continue;
        result.conflicts.remove(id);
        result.impossible.remove(id);
        auto task=byId[id];const auto &facts=task.execution;
        if(facts.status==ExecutionStatus::Completed){
            result.dates[id]={facts.actualStart,facts.actualFinish};result.productiveIntervals[id]={};
            for(const auto &resource:taskResources(task))if(resource.occupancy==OccupancyMode::UntilReleaseEvent && facts.actualOccupancy.contains(resource.id)){
                const auto release=result.dates.value(resource.releaseEventId.value_or(-1)).finish;
                auto from=statusFloor.isValid()?statusFloor:facts.actualFinish;
                if(!release.isValid()){
                    holds[*resource.releaseEventId].append({id,resource.id,facts.actualDemand.value(resource.id,resource.demand),from});
                    continue;
                }
                if(release>from){
                    allocations[resource.id].append({from,release,facts.actualDemand.value(resource.id,resource.demand),id});
                    result.occupancy[id][resource.id]={{from,release}};
                }
            }
            result.reasons[id]="已实际完工";continue;
        }
        if(facts.status==ExecutionStatus::Cancelled){result.reasons[id]="已取消，未解除的后继仍待排";continue;}
        if(facts.status==ExecutionStatus::Suspended && !facts.resumeAt.isValid()){result.reasons[id]="暂停，复工条件未知";continue;}
        if(facts.actualStart.isValid() && !statusFloor.isValid()){result.reasons[id]="请设置基准日以计算剩余工作";continue;}
        const auto minutes=forecastMinutes(task);
        if(!minutes){result.reasons[id]="缺少剩余工作估计或剩余量为零，请确认完工";continue;}
        task.durationMinutes=*minutes;
        if (task.type==ActivityType::Milestone) {
            if (task.eventStatus==EventStatus::Pending) {result.conflicts[id].append({"EVENT_PENDING",0,{},{}});result.reasons[id]=QStringLiteral("外部事件尚未发生");continue;}
            if (task.eventStatus==EventStatus::Occurred) {
                result.dates[id]={task.eventTime,task.eventTime};
                resolve(id);result.reasons[id]="按实际发生时间记录";continue;
            }
        }
        QStringList disabled;bool spatialOnly=true;
        for (const auto &r:task.resources) if (r.type!=ResourceType::Crew && !r.enabled && !(facts.actualStart.isValid() && r.occupancy==OccupancyMode::StartPhase)){disabled.append(r.name);spatialOnly&=r.type==ResourceType::Access || r.type==ResourceType::Workface;}
        if (!disabled.isEmpty()) {result.reasons[id]=(spatialOnly?"所需作业面或路径已停用：":"所需资源已停用：")+disabled.join("、");continue;}
        if(repair.unresolved.contains(id)){
            for(const auto &r:task.resources)if(r.occupancy==OccupancyMode::UntilReleaseEvent)
                result.conflicts[id].append({"UNRESOLVED_RELEASE",r.id,{*r.releaseEventId},{}});
            result.reasons[id]="释放事件未解析或资源自锁";continue;
        }
        QVector<int> unavailable;
        for (const auto &d:incoming[id]) if (!result.dates.contains(d.predecessor)) unavailable.append(d.predecessor);
        for (int pred:availabilityIncoming[id]) if (!result.dates.contains(pred)) unavailable.append(pred);
        if (!unavailable.isEmpty()) {
            result.conflicts[id].append({"PREDECESSOR_PENDING",0,unavailable,{}});
            bool event=false;QStringList names;
            for (int pred:unavailable) {event|=byId[pred].type==ActivityType::Milestone;names.append(byId[pred].name);}
            result.reasons[id]=event?QStringLiteral("等待前置事件：")+names.join(QStringLiteral("、")):QStringLiteral("前置任务尚未具备排程条件");continue;
        }
        QVector<QDateTime> constraints;
        if(facts.resumeAt.isValid())constraints.append(facts.resumeAt);
        if (statusFloor.isValid()) constraints.append(statusFloor);
        if (task.earliestStart.isValid()) constraints.append(usesWorkCalendar(task,calendar)?calendar.nextWorkTime(task.earliestStart):task.earliestStart);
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
                result.conflicts[id].append({"RELEASE_PENDING",resource.id,{},{}});
                waitingRelease=true;
            }
            double open=resource.demand;
            QVector<int> owners;
            for(const auto &list:std::as_const(holds))for(auto h:list)if(h.resource==resource.id){
                open+=h.demand;owners.append(h.owner);
            }
            if(!owners.isEmpty() && open>resource.capacity+1e-9){
                result.conflicts[id].append({"OPEN_HOLD",resource.id,owners,{}});
                waitingRelease=true;
            }
        }
        if(waitingRelease){result.reasons[id]="等待共享资源释放事件确认";continue;}
        bool held=false;
        for(const auto &resource:selectedResources)if(resource.demand>0){
            auto owners=retained.value(resource.id).values();
            std::sort(owners.begin(),owners.end());
            for(int owner:owners)if(owner!=id && !result.dates.contains(owner)){
                held=true;
                result.conflicts[id].append({"RETAINED_RESOURCE",resource.id,{owner},{}});
            }
        }
        if(held){result.reasons[id]="在施或暂停任务持续占用，尚未确定释放";continue;}
        auto logicalStart=constraints.isEmpty()?baseline:*std::max_element(constraints.begin(),constraints.end());
        calendar.poll(logicalStart.date());
        if(task.eventStatus==EventStatus::Planned){
            if(task.eventTime<statusFloor || (!incoming[id].isEmpty() && task.eventTime<logicalStart)){
                result.reasons[id]="外部预计时间早于前置条件或基准日，请确认";continue;
            }
            calendar.poll(task.eventTime.date());
            result.dates[id]={task.eventTime,task.eventTime};resolve(id);result.reasons[id]="按预计发生时间安排";continue;
        }
        QVector<Resource> fixed; QSet<int> workfaces,predecessorCrews;
        for (const auto &r:selectedResources) if (r.type!=ResourceType::Crew) {fixed.append(r);if(r.type==ResourceType::Workface) workfaces.insert(r.id);}
        for (const auto &d:incoming[id]) if (result.crewAssignments.contains(d.predecessor) && byId[d.predecessor].trade==task.trade) predecessorCrews.insert(result.crewAssignments[d.predecessor]);
        QVector<std::optional<Resource>> candidates{std::nullopt};
        if (task.needsSharedCrew()) {
            candidates.clear();
            for (const auto &r:pool) if (r.type==ResourceType::Crew && r.enabled && r.skills.contains(task.trade)) candidates.append(r);
            if (candidates.isEmpty()) {result.conflicts[id].append({"NO_SKILLED_CREW",0,{},{}});result.reasons[id]=QStringLiteral("没有具备“")+task.trade+QStringLiteral("”能力的可用班组，暂不排程");continue;}
        }
        QVector<Choice> choices;
        const auto needs=outstanding(site,id,&calendar);QString shortage;
        logicalStart=materialOpening(site,result,needs,logicalStart,statusFloor,shortage,&calendar);
        calendar.poll(logicalStart.date());
        if(!logicalStart.isValid()){
            for(int material:needs.keys()){
                ScheduleConflict c{"MATERIAL_SHORTAGE",0,{}, {},material};
                for(auto [other,reserved]:std::as_const(result.reservations).asKeyValueRange())
                    if(reserved.contains(material))c.blockers.append(other);
                result.conflicts[id].append(c);
            }
            result.reasons[id]=shortage;continue;
        }
        QString blockedSpace;
        QSet<QString> capacityExceeded;
        for (const auto &crew:candidates) {
            calendar.poll();
            if(crew && repair.avoidCrew.value(id,-1)==crew->id)continue;
            Choice choice;choice.resources=fixed;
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
            blockedSpace.clear();
            while(true){
                choice.slot=earliestResourceSlot(calendar,task,earliest,choice.resources,allocations,options);
                if(choice.slot.unavailable || !choice.slot.capacityExceeded.isEmpty())break;
                QString reason;auto opening=spaceOpening(site,id,choice.slot.dates,result,reason,&calendar);
                if(opening==choice.slot.dates.start)break;
                if(!opening.isValid()){blockedSpace=reason;break;}
                earliest=opening;
            }
            result.conflicts[id]+=choice.slot.conflicts;
            if(choice.slot.unavailable)continue;
            if(!blockedSpace.isEmpty()){
                for(const auto &need:site.spaceRequirements)if(need.taskId==id){
                    ScheduleConflict c{"SPACE_WINDOW",need.spaceId,{},choice.slot.dates};
                    for(const auto &effect:site.spaceChanges)if(effect.taskId && effect.spaceId==need.spaceId && effect.flag==need.flag && effect.value!=need.value)
                        c.blockers.append(effect.taskId);
                    result.conflicts[id].append(c);
                }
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
                        result.conflicts[id].append({"RESOURCE_WINDOW",r.id,{}, {dates.start,end}});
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
            if(!blockedSpace.isEmpty()){result.reasons[id]=locked.contains(id)?"空间状态循环或自锁；"+blockedSpace:blockedSpace;continue;}
            // Only an unconditional fixed demand gap proves local impossibility.
            for(const auto &r:fixed){
                double maximum=r.capacity;
                for(int n:r.dailyCapacity)maximum=std::max(maximum,double(n));
                if(r.demand>maximum+1e-9 && capacityExceeded.contains(r.name))result.impossible.insert(id);
            }
            if(std::any_of(result.conflicts[id].cbegin(),result.conflicts[id].cend(),[](const auto &c){return c.code=="CREW_CONTINUOUS_WINDOW";})){
                result.reasons[id]="连续任务无法装入班组工作时段";continue;
            }
            result.reasons[id]=capacityExceeded.isEmpty()
                ?QStringLiteral("所需作业面或路径已停用，任务无法排入其有效期")
                :QStringLiteral("资源需求超过容量：")+joined(capacityExceeded);
            continue;
        }
        auto key=[&](const Choice &c){return std::tuple(options.optimizationGoal==OptimizationGoal::Continuity && c.rank!=0,c.slot.dates.start,c.slot.dates.finish,preserve && priorCrew.value(id,-1)!=c.crewId,c.rank,c.idle,c.crewId);};
        const auto &choice=*std::min_element(choices.begin(),choices.end(),[&](const Choice &a,const Choice &b){return key(a)<key(b);});
        record(id,choice.slot.dates,choice.resources,choice.crewId,choice.slot.productiveIntervals);
        result.conflicts.remove(id);
        for(const auto &r:taskResources(task))if(r.occupancy==OccupancyMode::UntilReleaseEvent && !result.dates.contains(*r.releaseEventId)){
            auto from=facts.actualStart.isValid()?statusFloor:choice.slot.dates.start;
            holds[*r.releaseEventId].append({id,r.id,r.demand,from});
        }
        resolve(id);
        QStringList reasons;
        if(!needs.isEmpty()){
            result.reservations[id]=needs;
            reasons<<"开始一次性预留剩余材料（预计到货仅作预测，见时间线）";
        }
        if(task.production.mode==DurationMode::QuantityDriven)reasons<<QString("%1：%2 有效分钟").arg(facts.remainingDurationMinutes?"人工剩余覆盖":"单班组产量预测").arg(*minutes);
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
    return result;
}
QDateTime projectFinish(const ScheduleResult &result) {
    QDateTime finish;
    for (const auto &span:result.dates) if (!finish.isValid() || span.finish>finish) finish=span.finish;
    return finish;
}
struct SwitchCount {int total=0;QMap<QPair<int,int>,int> transitions;};
SwitchCount groupSwitchCount(const ScheduleResult &result,const QMap<int,Activity> &tasks) {
    QMap<int,QVector<QPair<QDateTime,int>>> timelines;
    for (auto it=result.crewAssignments.cbegin();it!=result.crewAssignments.cend();++it) {
        if (!result.dates.contains(it.key())) continue;
        const auto &task=tasks[it.key()];
        timelines[it.value()].append({result.dates[it.key()].start,task.parentId.value_or(it.key())});
    }
    SwitchCount count;
    for (auto timeline:timelines) {
        std::sort(timeline.begin(),timeline.end());
        for (qsizetype i=1;i<timeline.size();++i) {
            int previous=timeline[i-1].second,current=timeline[i].second;
            if (previous==current) continue;
            ++count.total; ++count.transitions[qMakePair(std::min(previous,current),std::max(previous,current))];
        }
    }
    return count;
}
struct Search {
    const ScheduleModel &model;
    const ScheduleOptions &options;
    SiteConditions site;
    QMap<int,Activity> tasks;
    std::optional<ScheduleResult> best;
    int candidates=0,verified=0;

    Search(const ScheduleModel &m,const ScheduleOptions &o):model(m),options(o),site(compiledSite(m)){
        for(const auto &a:m.tasks)tasks.insert(a.id,a);
    }
    bool better(const ScheduleResult &a,const ScheduleResult &b) const {
        if(a.status==ScheduleStatus::Invalid)return false;
        if(b.status==ScheduleStatus::Invalid)return true;
        if(!b.pendingTaskIds.contains(a.pendingTaskIds))return false;
        if(a.pendingTaskIds.size()!=b.pendingTaskIds.size())return true;
        if(options.optimizationGoal==OptimizationGoal::Stable)return false;
        if(options.optimizationGoal==OptimizationGoal::Continuity){
            int left=groupSwitchCount(a,tasks).total,right=groupSwitchCount(b,tasks).total;
            if(left!=right)return left<right;
        }
        return projectFinish(a)<projectFinish(b);
    }
    // Each attempt replays the original facts into fresh calendars, allocations,
    // reservations and crew history. No mutable solver state survives a rollback.
    ScheduleResult attempt(const QVector<Dependency> &links,OptimizationGoal goal,bool grouped=true,Repair repair={}){
        auto settings=options;settings.optimizationGoal=goal;
        for(;;){
            model.calendar.poll();
            if(candidates>=options.maxCandidates)throw Limit{"candidate_limit"};
            ++candidates;
            auto r=calculateBase(model.tasks,links,model.projectStart,model.calendar,model.availableResources,site,settings,grouped,repair);
            bool rollback=false;
            for(auto [id,list]:std::as_const(r.conflicts).asKeyValueRange())for(const auto &conflict:list){
                if(conflict.code=="UNRESOLVED_RELEASE" && r.forecast.contains(id)){
                    repair.unresolved.insert(id);rollback=true;
                }
            }
            if(rollback)continue;
            SchedulingEngine::validate(model,options,r);
            ++verified;
            if(!best || better(r,*best))best=r;
            return r;
        }
    }
    void repairConflicts(const ScheduleResult &base,const Repair &previous,int depth){
        if(depth>=options.repairDepth || best->isComplete())return;
        QVector<int> pending=base.conflicts.keys();
        auto urgency=[&](int id){
            QDateTime end;
            for(const auto &c:base.conflicts.value(id))if(c.code=="RESOURCE_WINDOW" && c.window.finish.isValid())
                if(!end.isValid() || c.window.finish<end)end=c.window.finish;
            return std::tuple(!end.isValid(),end,-qint64(tasks[id].priority),id);
        };
        std::sort(pending.begin(),pending.end(),[&](int a,int b){return urgency(a)<urgency(b);});
        auto tryChange=[&](const Repair &change){
            auto r=attempt(model.dependencies,OptimizationGoal::Earliest,false,change);
            if(!best->isComplete())repairConflicts(r,change,depth+1);
        };
        for(int id:pending){
            if(best->isComplete() || base.impossible.contains(id))continue;
            const auto list=base.conflicts.value(id);
            QVector<int> blockers;
            for(const auto &c:list)if(c.code=="CAPACITY" || c.code=="MATERIAL_SHORTAGE" || c.code=="SPACE_WINDOW")
                blockers+=c.blockers;
            if(blockers.isEmpty())continue;
            if(!previous.promote.contains(id)){
                Repair next=previous;
                next.promote.append(id);
                const auto task=tasks.value(id);
                for(const auto &r:task.resources)for(auto gate:{r.activationEventId,r.deactivationEventId})
                    if(gate && !next.promote.contains(*gate))next.promote.append(*gate);
                // Promote the real prerequisites as well, so that an urgent task
                // behind a gate can compete with initially ready activities.
                for(qsizetype i=previous.promote.size();i<next.promote.size();++i){
                    model.calendar.poll();
                    for(const auto &d:model.dependencies)
                        if(d.successor==next.promote[i] && !next.promote.contains(d.predecessor))next.promote.append(d.predecessor);
                }
                tryChange(next);
            }
            for(int other:blockers){
                if(best->isComplete())return;
                if(!base.crewAssignments.contains(other) || previous.avoidCrew.contains(other))continue;
                auto next=previous;next.avoidCrew[other]=base.crewAssignments[other];
                tryChange(next);
            }
        }
    }
    void optimize(const QVector<Dependency> &dependencies,int rounds=3){
        const auto goal=options.optimizationGoal;
        attempt(dependencies,goal);
        if(goal==OptimizationGoal::Stable && !best->isComplete())attempt(dependencies,OptimizationGoal::Earliest);
        if(goal==OptimizationGoal::Earliest){
            attempt(dependencies,OptimizationGoal::Continuity);
            attempt(dependencies,OptimizationGoal::Stable);
        }
        if(goal!=OptimizationGoal::Continuity || best->dates.isEmpty())return;
        attempt(dependencies,goal,false);
        const auto &byId=tasks;
        Edges children;QSet<int> leaves;
        for(const auto &task:tasks)if(task.parentId)children[*task.parentId].append(task.id);
        for(const auto &task:tasks)if(!children.contains(task.id))leaves.insert(task.id);
        QMap<QPair<int,int>,int> relationGroupCounts;
        for (const auto &d:dependencies) {
            const auto &a=byId[d.predecessor];const auto &b=byId[d.successor];
            if (a.independentCrew || b.independentCrew) continue;
            if (!a.parentId || !b.parentId || a.parentId==b.parentId || a.trade!=b.trade) continue;
            ++relationGroupCounts[{*a.parentId,*b.parentId}];
        }
        const auto switches=groupSwitchCount(*best,byId);
        for (auto it=switches.transitions.cbegin();it!=switches.transitions.cend();++it) {
            int left=it.key().first,right=it.key().second;
            if (it.value()<2 || !children.contains(left) || !children.contains(right)) continue;
            if (!relationGroupCounts.contains({left,right})) relationGroupCounts[{left,right}]=0;
            if (!relationGroupCounts.contains({right,left})) relationGroupCounts[{right,left}]=0;
        }
        QVector<std::tuple<int,int,int,int>> scores;
        for (auto it=relationGroupCounts.cbegin();it!=relationGroupCounts.cend();++it) {
            int a=it.key().first,b=it.key().second;
            int transitions=switches.transitions.value({std::min(a,b),std::max(a,b)});
            if ((it.value()>=2 || transitions>=2) && transitions>0) scores.append({transitions,it.value(),a,b});
        }
        std::sort(scores.begin(),scores.end(),std::greater<>());
        if (scores.size()>8) scores.resize(8);
        QSet<QPair<int,int>> dependencyPairs;Edges outgoing;
        for (const auto &d:dependencies) {dependencyPairs.insert({d.predecessor,d.successor});outgoing[d.predecessor].append(d.successor);}
        std::optional<QPair<int,int>> selectedEdge;QVector<Dependency> selectedBarriers;
        for (const auto &[transitionCount,relationCount,predecessorGroup,successorGroup]:scores) {
            Q_UNUSED(transitionCount);Q_UNUSED(relationCount);
            QVector<int> before,after;
            for (int id:children[predecessorGroup]) if (leaves.contains(id) && !byId[id].independentCrew) before.append(id);
            for (int id:children[successorGroup]) if (leaves.contains(id) && !byId[id].independentCrew) after.append(id);
            if (before.isEmpty() || after.isEmpty()) continue;
            bool cycle=false;
            for(int a:before)for(int b:after){model.calendar.poll();if(reachable(outgoing,b,a))cycle=true;}
            if (cycle) continue;
            QVector<Dependency> barriers;
            for (int a:before) for (int b:after) if (!dependencyPairs.contains({a,b})) barriers.append({a,b});
            if (barriers.isEmpty()) continue;
            const auto previous=*best;
            auto candidate=attempt(dependencies+barriers,goal,false);
            if(better(candidate,previous)){
                selectedEdge=qMakePair(predecessorGroup,successorGroup);selectedBarriers=barriers;
            }
        }
        if(selectedEdge){
            if(rounds>1)optimize(dependencies+selectedBarriers,rounds-1);
            for(int group:{selectedEdge->first,selectedEdge->second})for(int id:children[group]){
                if(!leaves.contains(id) || byId[id].independentCrew)continue;
                best->reasons[id]+=QStringLiteral("；按同一任务组连续施工优化");
                if(best->pending.contains(id))best->pending[id]=best->reasons[id];
            }
        }
    }
};
}
namespace pf {
ScheduleResult SchedulingEngine::calculate(const ScheduleModel &input,const ScheduleOptions &options) try {
    checkCancellation(options);
    QElapsedTimer timer;timer.start();
    auto copy=input;
    copy.calendar.checkpoint=[&](QDate){checkCancellation(options);};
    auto model=normalize(std::move(copy),options);
    qint64 remaining=options.maxIterations;
    const auto horizon=std::max(model.projectStart.date(),options.statusDate).addDays(options.horizonDays);
    model.calendar.checkpoint=[&](QDate date){
        checkCancellation(options);
        if(date.isValid() && date>horizon)throw Limit{"horizon_limit"};
        if(--remaining<0)throw Limit{"iteration_limit"};
        if(options.timeoutMs && timer.hasExpired(options.timeoutMs))throw Limit{"timeout"};
    };
    Search search(model,options);
    QString stop;
    try{
        search.optimize(model.dependencies);
        const auto initial=*search.best;
        search.repairConflicts(initial,{},0);
    }catch(const Limit &limit){stop=limit.reason;}
    checkCancellation(options);
    ScheduleResult result;
    if(search.best)result=std::move(*search.best);
    else{
        result.status=ScheduleStatus::Invalid;
        result.violations[0]<<"搜索预算耗尽，尚无经过校验的候选方案";
    }
    result.candidates=search.candidates;result.verified=search.verified;
    if(stop.isEmpty()){
        if(result.status==ScheduleStatus::Invalid)stop="no_valid_candidate";
        else if(!result.impossible.isEmpty())stop="task_capacity_gap";
        else if(!result.pendingTaskIds.isEmpty()){
            stop="unresolved";
            for(const auto &list:std::as_const(result.conflicts))for(const auto &c:list)
                if(c.code=="RESOURCE_WINDOW" || c.code=="UNRESOLVED_RELEASE" || c.code=="CAPACITY" || c.code=="RELEASE_TOO_EARLY")
                    stop="search_exhausted";
        }
        else stop="completed";
    }
    result.termination=stop;
    for(auto it=result.historicalConflicts.cbegin();it!=result.historicalConflicts.cend();++it)if(it.key())result.reasons[it.key()]+="；历史异常："+it.value().join("、");
    return result;
}catch(const CancelledCalculation &){
    ScheduleResult cancelled;cancelled.status=ScheduleStatus::Cancelled;cancelled.termination="cancelled";return cancelled;
}
ScheduleResult SchedulingEngine::calculate(const QVector<Activity> &tasks,const QVector<Dependency> &dependencies,
    QDateTime projectStart,const WorkCalendar &calendar,const std::optional<QVector<Resource>> &resources,const ScheduleOptions &options) {
    return calculate(ScheduleModel{tasks,dependencies,projectStart,calendar,resources},options);
}
}
