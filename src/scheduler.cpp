#include "planforge/scheduler.h"
#include "planforge/resource_allocation.h"
#include "planforge/site_conditions.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace {
using namespace pf;
using Edges=QMap<int,QVector<int>>;
struct CancelledCalculation {};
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
void validateResource(const Resource &r) {
    token(r.type);
    if (!std::isfinite(r.capacity) || !std::isfinite(r.demand) || r.capacity<0 || r.demand<0)
        throw std::invalid_argument("资源容量或需求无效");
    for (auto it=r.dailyCapacity.cbegin();it!=r.dailyCapacity.cend();++it) {
        if (!it.key().isValid() || it.value()<=0)
            throw std::invalid_argument("班组每日容量无效");
    }
}
struct History {Span dates; QSet<int> workfaces; std::optional<int> parent;};
struct Choice {ResourceSlot slot; int rank=0; double idle=0; int crewId=-1; QVector<Resource> resources;};
ScheduleResult calculateBase(const QVector<Activity> &tasks,const QVector<Dependency> &dependencies,QDateTime projectStart,
    const WorkCalendar &calendar,const std::optional<QVector<Resource>> &availableResources,const SiteConditions &site,const ScheduleOptions &options,bool groupContinuity=true) {
    if (tasks.isEmpty()) return {};
    calendar.validate();
    if (!projectStart.isValid()) throw std::invalid_argument("无效项目起点");
    QMap<int,Activity> byId; Edges children;QSet<int> summaries;
    for(const auto &task:tasks)if(task.parentId)summaries.insert(*task.parentId);
    for (const auto &task:tasks) {
        token(task.type); token(task.calendar); token(task.eventStatus);
        if((summaries.contains(task.id) || task.type==ActivityType::Milestone) && (task.execution.status!=ExecutionStatus::Unknown || task.production.mode!=DurationMode::Fixed))
            throw std::invalid_argument("含实绩或生产率的活动不能作为汇总或里程碑");
        if(task.type!=ActivityType::Milestone && task.eventStatus!=EventStatus::Derived)throw std::invalid_argument("普通活动不能使用里程碑状态");
        if (byId.contains(task.id)) throw std::invalid_argument("重复任务编号");
        // An all-event summary has a zero aggregate duration; it consumes no time itself.
        if (task.durationMinutes<0 || (task.durationMinutes==0 && task.type!=ActivityType::Milestone && !summaries.contains(task.id)) || (task.type==ActivityType::Milestone && task.durationMinutes!=0)) throw std::invalid_argument("任务工期无效");
        for (const auto &r:task.resources) validateResource(r);
        byId[task.id]=task;
        if (task.parentId) children[*task.parentId].append(task.id);
    }
    QSet<int> leaves;
    for (const auto &task:tasks) {
        if (!children.contains(task.id)) leaves.insert(task.id);
        QSet<int> ancestors{task.id}; auto parent=task.parentId;
        while (parent) {
            if (!byId.contains(*parent)) throw std::invalid_argument("父任务不存在");
            if (ancestors.contains(*parent)) throw std::invalid_argument("任务层级成环");
            ancestors.insert(*parent); parent=byId[*parent].parentId;
        }
    }
    QVector<Resource> pool=availableResources.value_or(QVector<Resource>{});
    if (!availableResources) {
        QSet<int> seen;
        for (const auto &task:tasks) for (const auto &r:taskResources(task)) if (!seen.contains(r.id)) {seen.insert(r.id); pool.append(r);}
    }
    QMap<int,Resource> resourcesById;
    for (const auto &r:pool) {validateResource(r); resourcesById[r.id]=r;}
    const bool preserve=options.optimizationGoal==OptimizationGoal::Stable && options.resourceLevelingMode==ResourceLevelingMode::Delay;
    QMap<int,QVector<Dependency>> incoming; Edges outgoing,stableIncoming,availabilityIncoming;
    QMap<int,int> indegree; for (int id:leaves) indegree[id]=0;
    QSet<QPair<int,int>> relationPairs,availabilityPairs,stablePairs;
    for (const auto &d:dependencies) {
        token(d.calendar);
        if (!leaves.contains(d.predecessor) || !leaves.contains(d.successor)) throw std::invalid_argument("汇总任务不能参与任务关系，请只连接最末级任务");
        if (!std::isfinite(d.lagDays) || d.lagDays < 0)
            throw std::invalid_argument("关系间隔必须非负");
        incoming[d.successor].append(d); outgoing[d.predecessor].append(d.successor); ++indegree[d.successor]; relationPairs.insert({d.predecessor,d.successor});
    }
    auto leafOrder=leaves.values(); std::sort(leafOrder.begin(),leafOrder.end());
    for (int id:leafOrder) for (const auto &r:taskResources(byId[id])) if (r.activationEventId) {
        int activation=*r.activationEventId; auto pair=qMakePair(activation,id);
        if (!leaves.contains(activation) || activation==id || availabilityPairs.contains(pair)) continue;
        // The gate constrains the start even when a process relation already orders the pair.
        availabilityPairs.insert(pair); availabilityIncoming[id].append(activation);
        if (!relationPairs.contains(pair) && !reachable(outgoing,id,activation)) {
            outgoing[activation].append(id); ++indegree[id];
        }
    }
    QSet<int> locked;
    QSet<int> releaseCycles;
    for(int id:leafOrder)for(const auto &resource:byId[id].resources)if(resource.occupancy==OccupancyMode::UntilReleaseEvent){
        int event=resource.releaseEventId.value_or(-1);
        if(!leaves.contains(event) || byId[event].type!=ActivityType::Milestone || reachable(outgoing,id,event)){
            releaseCycles.insert(id);continue;
        }
        if(!outgoing[event].contains(id)){outgoing[event].append(id);++indegree[id];}
        for(int other:leafOrder){
            if(other==id || outgoing[id].contains(other) || reachable(outgoing,other,id))continue;
            const auto &demands=byId[other].resources;
            if(std::any_of(demands.cbegin(),demands.cend(),[&](const Resource &demand){return demand.id==resource.id;})){
                outgoing[id].append(other);++indegree[other];
            }
        }
    }
    for(int id:leafOrder)for(const auto &resource:byId[id].resources)if(resource.deactivationEventId){
        const auto event=*resource.deactivationEventId;
        if(!leaves.contains(event) || outgoing[event].contains(id) || reachable(outgoing,id,event))continue;
        outgoing[event].append(id);++indegree[id];
    }
    for(const auto &delivery:site.stock)if(delivery.kind==StockKind::Expected && delivery.taskId){
        for(const auto &need:site.stock)if(need.kind==StockKind::Demand && need.materialId==delivery.materialId){
            if(reachable(outgoing,need.taskId,delivery.taskId) || outgoing[delivery.taskId].contains(need.taskId))continue;
            outgoing[delivery.taskId].append(need.taskId);++indegree[need.taskId];
        }
    }
    for(const auto &need:site.spaceRequirements)for(const auto &change:site.spaceChanges){
        if(!change.taskId || need.spaceId!=change.spaceId || need.flag!=change.flag || change.value!=need.value)continue;
        if(reachable(outgoing,need.taskId,change.taskId)){locked.insert(need.taskId);continue;}
        if(!outgoing[change.taskId].contains(need.taskId)){outgoing[change.taskId].append(need.taskId);++indegree[need.taskId];}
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
    auto priority=[&](int id){const auto &t=byId[id];return std::tuple(!t.execution.actualStart.isValid(),-t.priority,t.sortOrder,id);};
    QVector<int> queue,order; std::optional<int> activeGroup;
    for (auto it=indegree.cbegin();it!=indegree.cend();++it) if (it.value()==0) queue.append(it.key());
    while (!queue.isEmpty()) {
        checkCancellation(options);
        auto queueKey=[&](int id){const auto &t=byId[id]; bool continues=options.optimizationGoal==OptimizationGoal::Continuity && groupContinuity && activeGroup && t.needsSharedCrew() && t.parentId && t.parentId==activeGroup; return std::tuple(continues?0:1,priority(id));};
        std::sort(queue.begin(),queue.end(),[&](int a,int b){return queueKey(a)<queueKey(b);});
        int id=queue.takeFirst(); order.append(id);
        if (options.optimizationGoal==OptimizationGoal::Continuity && groupContinuity && byId[id].needsSharedCrew() && byId[id].parentId) activeGroup=byId[id].parentId;
        for (int succ:outgoing[id]) if (--indegree[succ]==0) queue.append(succ);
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
    for(int id:leafOrder){
        const auto &facts=byId[id].execution;
        facts.validate(statusFloor);
        if(facts.status!=ExecutionStatus::Unknown)result.actuals[id]=facts;
        if(facts.status!=ExecutionStatus::Cancelled)for(const auto &resource:byId[id].resources){
            if(resource.occupancy!=OccupancyMode::UntilReleaseEvent)continue;
            const auto event=byId.value(resource.releaseEventId.value_or(-1));
            if(releaseCycles.contains(id) || event.eventStatus==EventStatus::Pending)unknownRelease.insert(resource.id);
        }
        if(facts.status==ExecutionStatus::Suspended || facts.status==ExecutionStatus::InProgress)
            for(const auto &resource:taskResources(byId[id]))if(resource.type!=ResourceType::Crew && resource.demand>0 &&
                (resource.occupancy==OccupancyMode::FullActivitySpan || resource.occupancy==OccupancyMode::UntilReleaseEvent))retained[resource.id].insert(id);
        for(auto it=facts.actualOccupancy.cbegin();it!=facts.actualOccupancy.cend();++it)
            for(const auto &part:it.value())allocations[it.key()].append({part.start,part.finish,1,id,{part}});
        if(facts.actualCrewId)for(const auto &part:facts.actualWorkIntervals)
            allocations[*facts.actualCrewId].append({part.start,part.finish,1,id,{part}});
    }
    for (int id:order) {
        checkCancellation(options);
        auto &task=byId[id];const auto &facts=task.execution;
        if(facts.status==ExecutionStatus::Completed){
            result.dates[id]={facts.actualStart,facts.actualFinish};result.productiveIntervals[id]={};
            for(const auto &resource:taskResources(task))if(resource.occupancy==OccupancyMode::UntilReleaseEvent && facts.actualOccupancy.contains(resource.id)){
                const auto release=result.dates.value(resource.releaseEventId.value_or(-1)).finish;
                if(!release.isValid()){unknownRelease.insert(resource.id);continue;}
                auto from=statusFloor.isValid()?statusFloor:facts.actualFinish;
                if(release>from){
                    allocations[resource.id].append({from,release,resource.demand,id});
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
        if(task.production.mode==DurationMode::QuantityDriven && !task.needsSharedCrew()){result.reasons[id]="工程量模式需要分配一个共享班组";continue;}
        task.durationMinutes=*minutes;
        if (task.type==ActivityType::Milestone) {
            if (task.eventStatus==EventStatus::Pending) {result.reasons[id]=QStringLiteral("外部事件尚未发生");continue;}
            if (task.eventStatus==EventStatus::Occurred) {
                if (!task.eventTime.isValid()) {result.reasons[id]=QStringLiteral("事件尚未填写发生时间");continue;}
                result.dates[id]={task.eventTime,task.eventTime};
                result.reasons[id]="按实际发生时间记录";continue;
            }
        }
        QStringList disabled;bool spatialOnly=true;
        for (const auto &r:task.resources) if (r.type!=ResourceType::Crew && !r.enabled){disabled.append(r.name);spatialOnly&=r.type==ResourceType::Access || r.type==ResourceType::Workface;}
        if (!disabled.isEmpty()) {result.reasons[id]=(spatialOnly?"所需作业面或路径已停用：":"所需资源已停用：")+disabled.join("、");continue;}
        if(releaseCycles.contains(id)){result.reasons[id]="释放事件无效、循环或自锁";continue;}
        QVector<int> unavailable;
        for (const auto &d:incoming[id]) if (!result.dates.contains(d.predecessor)) unavailable.append(d.predecessor);
        for (int pred:availabilityIncoming[id]) if (!result.dates.contains(pred)) unavailable.append(pred);
        if (!unavailable.isEmpty()) {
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
        for (int pred:availabilityIncoming[id]) constraints.append(usesWorkCalendar(task,calendar)?calendar.nextWorkTime(result.dates[pred].finish):result.dates[pred].finish);
        auto selectedResources=taskResources(task);
        bool waitingRelease=false;
        for(auto &resource:selectedResources){
            if(resource.occupancy==OccupancyMode::UntilReleaseEvent){
                resource.releaseAt=result.dates.value(*resource.releaseEventId).finish;
                if(!resource.releaseAt.isValid())unknownRelease.insert(resource.id);
            }
            if(unknownRelease.contains(resource.id))waitingRelease=true;
        }
        if(waitingRelease){result.reasons[id]="等待共享资源释放事件确认";continue;}
        bool held=false;
        for(const auto &resource:selectedResources)if(resource.demand>0)for(int owner:retained.value(resource.id))
            if(owner!=id && !result.dates.contains(owner))held=true;
        if(held){result.reasons[id]="在施或暂停任务持续占用，尚未确定释放";continue;}
        for (const auto &r:selectedResources) if (r.availableFrom.isValid()) constraints.append(civil(r.availableFrom,usesWorkCalendar(task,calendar)?calendar.sessions.first().first:QTime(0,0)));
        auto logicalStart=constraints.isEmpty()?baseline:*std::max_element(constraints.begin(),constraints.end());
        if(task.type==ActivityType::Milestone && task.eventStatus==EventStatus::Planned){
            if(!task.eventTime.isValid()){result.reasons[id]="事件尚未填写发生时间";continue;}
            if(task.eventTime<statusFloor || (!incoming[id].isEmpty() && task.eventTime<logicalStart)){
                result.reasons[id]="外部预计时间早于前置条件或基准日，请确认";continue;
            }
            result.dates[id]={task.eventTime,task.eventTime};result.reasons[id]="按预计发生时间安排";continue;
        }
        QVector<Resource> fixed; QSet<int> workfaces,predecessorCrews;
        for (const auto &r:selectedResources) if (r.type!=ResourceType::Crew) {fixed.append(r);if(r.type==ResourceType::Workface) workfaces.insert(r.id);}
        for (const auto &d:incoming[id]) if (result.crewAssignments.contains(d.predecessor) && byId[d.predecessor].trade==task.trade) predecessorCrews.insert(result.crewAssignments[d.predecessor]);
        QVector<std::optional<Resource>> candidates{std::nullopt};
        if (task.needsSharedCrew()) {
            candidates.clear();
            for (const auto &r:pool) if (r.type==ResourceType::Crew && r.enabled && r.skills.contains(task.trade)) candidates.append(r);
            if (candidates.isEmpty()) {result.reasons[id]=QStringLiteral("没有具备“")+task.trade+QStringLiteral("”能力的可用班组，暂不排程");continue;}
        }
        QVector<Choice> choices;
        const auto needs=outstanding(site,id);QString shortage;
        logicalStart=materialOpening(site,result,needs,logicalStart,statusFloor,shortage);
        if(!logicalStart.isValid()){result.reasons[id]=shortage;continue;}
        QString blockedSpace;
        QSet<QString> capacityExceeded;
        for (const auto &crew:candidates) {
            Choice choice;choice.resources=fixed;
            if (crew) {choice.resources.append(*crew);choice.resources.last().occupancy=task.crewOccupancy;choice.crewId=crew->id;}
            auto earliest=logicalStart;
            if(crew && crew->availableFrom.isValid())earliest=std::max(earliest,civil(crew->availableFrom,QTime(0,0)));
            if(crew && crew->activationEventId){
                if(!result.dates.contains(*crew->activationEventId))continue;
                earliest=std::max(earliest,result.dates[*crew->activationEventId].finish);
            }
            blockedSpace.clear();
            while(true){
                choice.slot=earliestResourceSlot(calendar,task,earliest,choice.resources,allocations,options);
                if(!choice.slot.capacityExceeded.isEmpty())break;
                QString reason;auto opening=spaceOpening(site,id,choice.slot.dates,result,reason);
                if(opening==choice.slot.dates.start)break;
                if(!opening.isValid()){blockedSpace=reason;break;}
                earliest=opening;
            }
            if(!blockedSpace.isEmpty())continue;
            if (!choice.slot.capacityExceeded.isEmpty()) {
                capacityExceeded.unite(choice.slot.capacityExceeded);
                continue;
            }
            QVector<QDateTime> latest;
            for (const auto &r:choice.resources) {
                if(r.occupancy==OccupancyMode::UntilReleaseEvent)latest.append(r.releaseAt);
                if (r.availableUntil.isValid()) latest.append(civil(r.availableUntil.addDays(1),QTime(0,0)));
                if (r.deactivationEventId) {
                    int event=*r.deactivationEventId;
                    if (result.dates.contains(event)) latest.append(result.dates[event].start);
                    else if(byId.contains(event) && byId[event].eventStatus==EventStatus::Occurred)latest.append(byId[event].eventTime);
                    else if(!byId.contains(event) || byId[event].eventStatus==EventStatus::Pending)latest.append(QDateTime());
                }
            }
            if (!latest.isEmpty() && choice.slot.dates.finish>*std::min_element(latest.begin(),latest.end())) continue;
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
            if(!capacityExceeded.isEmpty())result.impossible.insert(id);
            result.reasons[id]=capacityExceeded.isEmpty()
                ?QStringLiteral("所需作业面或路径已停用，任务无法排入其有效期")
                :QStringLiteral("资源需求超过容量：")+joined(capacityExceeded);
            continue;
        }
        auto key=[&](const Choice &c){return std::tuple(options.optimizationGoal==OptimizationGoal::Continuity && c.rank!=0,c.slot.dates.start,c.slot.dates.finish,preserve && priorCrew.value(id,-1)!=c.crewId,c.rank,c.idle,c.crewId);};
        const auto &choice=*std::min_element(choices.begin(),choices.end(),[&](const Choice &a,const Choice &b){return key(a)<key(b);});
        record(id,choice.slot.dates,choice.resources,choice.crewId,choice.slot.productiveIntervals);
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
    for(int id:leafOrder){
        const auto &task=byId[id];
        if(statusFloor.isValid() && task.type!=ActivityType::Milestone && task.execution.status==ExecutionStatus::Unknown)
            result.reasons[id].prepend("实绩未知，按未开工预测；");
        if(task.execution.actualStart.isValid() && task.execution.status!=ExecutionStatus::Completed && result.dates.contains(id))
            result.reasons[id].prepend("剩余工作预测；");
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
ScheduleResult calculateOptimized(const QVector<Activity> &tasks,const QVector<Dependency> &dependencies,QDateTime projectStart,
    const WorkCalendar &calendar,const std::optional<QVector<Resource>> &resources,const SiteConditions &site,const ScheduleOptions &options,
    bool compare=true,bool groupContinuity=true,int rounds=3) {
    auto result=calculateBase(tasks,dependencies,projectStart,calendar,resources,site,options,groupContinuity);
    if (!compare) return result;
    if(options.optimizationGoal==OptimizationGoal::Stable && !result.pendingTaskIds.isEmpty()){
        auto fallback=options;fallback.optimizationGoal=OptimizationGoal::Earliest;
        auto alternative=calculateBase(tasks,dependencies,projectStart,calendar,resources,site,fallback);
        if(result.pendingTaskIds.contains(alternative.pendingTaskIds) && alternative.pendingTaskIds.size()<result.pendingTaskIds.size())return alternative;
    }
    if (options.optimizationGoal==OptimizationGoal::Earliest) {
        for (auto goal:{OptimizationGoal::Continuity,OptimizationGoal::Stable}) {
            auto alternativeOptions=options;alternativeOptions.optimizationGoal=goal;
            auto candidate=calculateOptimized(tasks,dependencies,projectStart,calendar,resources,site,alternativeOptions,false);
            const auto &pending=candidate.pendingTaskIds;
            if (!result.pendingTaskIds.contains(pending)) continue;
            if (pending.size()<result.pendingTaskIds.size() || projectFinish(candidate)<projectFinish(result))
                result=std::move(candidate);
        }
        return result;
    }
    if (result.dates.isEmpty() || options.optimizationGoal!=OptimizationGoal::Continuity || !groupContinuity || rounds<=0) return result;
    QMap<int,Activity> byId;Edges children;QSet<int> leaves;
    for (const auto &task:tasks) {byId[task.id]=task;if(task.parentId)children[*task.parentId].append(task.id);}
    for (const auto &task:tasks) if (!children.contains(task.id)) leaves.insert(task.id);
    auto quality=[&](const ScheduleResult &candidate){return qMakePair(groupSwitchCount(candidate,byId).total,projectFinish(candidate));};
    auto alternative=calculateOptimized(tasks,dependencies,projectStart,calendar,resources,site,options,false,false);
    if (alternative.dates.keys()==result.dates.keys() && quality(alternative)<quality(result)) result=alternative;
    QMap<QPair<int,int>,int> relationGroupCounts;
    for (const auto &d:dependencies) {
        const auto &a=byId[d.predecessor];const auto &b=byId[d.successor];
        if (a.independentCrew || b.independentCrew) continue;
        if (!a.parentId || !b.parentId || a.parentId==b.parentId || a.trade!=b.trade) continue;
        ++relationGroupCounts[{*a.parentId,*b.parentId}];
    }
    const auto switches=groupSwitchCount(result,byId);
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
    auto bestQuality=quality(result);
    for (const auto &[transitionCount,relationCount,predecessorGroup,successorGroup]:scores) {
        Q_UNUSED(transitionCount);Q_UNUSED(relationCount);
        QVector<int> before,after;
        for (int id:children[predecessorGroup]) if (leaves.contains(id) && !byId[id].independentCrew) before.append(id);
        for (int id:children[successorGroup]) if (leaves.contains(id) && !byId[id].independentCrew) after.append(id);
        if (before.isEmpty() || after.isEmpty()) continue;
        bool cycle=false;
        for (int a:before) for (int b:after) if (reachable(outgoing,b,a)) cycle=true;
        if (cycle) continue;
        QVector<Dependency> barriers;
        for (int a:before) for (int b:after) if (!dependencyPairs.contains({a,b})) barriers.append({a,b});
        if (barriers.isEmpty()) continue;
        auto candidate=calculateOptimized(tasks,dependencies+barriers,projectStart,calendar,resources,site,options,false,false);
        if (candidate.dates.keys()!=result.dates.keys()) continue;
        auto candidateQuality=quality(candidate);
        if (candidateQuality<bestQuality) {
            result=candidate;bestQuality=candidateQuality;selectedEdge=qMakePair(predecessorGroup,successorGroup);selectedBarriers=barriers;
        }
    }
    if (selectedEdge) {
        if (rounds>1) {
            auto refined=calculateOptimized(tasks,dependencies+selectedBarriers,projectStart,calendar,resources,site,options,true,true,rounds-1);
            if (refined.dates.keys()==result.dates.keys() && quality(refined)<=bestQuality) result=refined;
        }
        for (int group:{selectedEdge->first,selectedEdge->second}) for (int id:children[group]) {
            if (!leaves.contains(id) || byId[id].independentCrew) continue;
            auto &reason=result.reasons[id];if (!reason.isEmpty()) reason+=QStringLiteral("；");reason+=QStringLiteral("按同一任务组连续施工优化");
        }
    }
    for (auto it=result.pending.begin();it!=result.pending.end();++it) it.value()=result.reasons.value(it.key());
    return result;
}
}
namespace pf {
ScheduleResult SchedulingEngine::calculate(const ScheduleModel &model,const ScheduleOptions &options) try {
    checkCancellation(options);
    token(options.optimizationGoal);token(options.resourceLevelingMode);
    model.calendar.validate();validateSite(model,options);
    auto result=calculateOptimized(model.tasks,model.dependencies,model.projectStart,model.calendar,model.availableResources,compiledSite(model),options);
    validate(model,options,result);
    checkCancellation(options);
    for(auto it=result.historicalConflicts.cbegin();it!=result.historicalConflicts.cend();++it)if(it.key())result.reasons[it.key()]+="；历史异常："+it.value().join("、");
    return result;
}catch(const CancelledCalculation &){
    ScheduleResult cancelled;cancelled.status=ScheduleStatus::Cancelled;return cancelled;
}
ScheduleResult SchedulingEngine::calculate(const QVector<Activity> &tasks,const QVector<Dependency> &dependencies,
    QDateTime projectStart,const WorkCalendar &calendar,const std::optional<QVector<Resource>> &resources,const ScheduleOptions &options) {
    return calculate(ScheduleModel{tasks,dependencies,projectStart,calendar,resources},options);
}
}
