#include "planforge/scheduler.h"
#include "planforge/resource_allocation.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace pf {
CriticalPathResult criticalPath(const ScheduleModel &model,const ScheduleResult &schedule,const ScheduleOptions &options){
    if(!schedule.causes.isEmpty() || schedule.legacy || schedule.stale)
        return criticalPath(model.tasks,model.dependencies,schedule,model.calendar,options.crewMaxDailyHours);
    auto m=SchedulingEngine::normalize(model,options);
    QMap<int,Resource> pool;
    if(m.availableResources)for(const auto &r:*m.availableResources)pool.insert(r.id,r);
    for(auto &a:m.tasks){
        a.assignedCrew.reset();
        auto crew=schedule.crewAssignments.value(a.id,-1);
        if(pool.contains(crew))a.assignedCrew=pool.value(crew);
    }
    return criticalPath(m.tasks,m.dependencies,schedule,m.calendar,options.crewMaxDailyHours);
}
CriticalPathResult criticalPath(const QVector<Activity> &tasks,const QVector<Dependency> &dependencies,
    const ScheduleResult &schedule,const WorkCalendar &calendar,std::optional<double> crewMaxDailyHours) {
    CriticalPathResult result;
    if(schedule.legacy || schedule.stale)return result;
    if(!schedule.causes.isEmpty() || !schedule.termination.isEmpty()){
        // Traverse only evidence from the selected, verified pass. No proximity tolerance.
        if(!schedule.publishable())return result;
        QMap<int,int> parents;
        for(const auto &task:tasks)if(task.parentId)parents[task.id]=*task.parentId;
        QVector<int> queue;
        auto include=[&](int id){
            if(!result.taskIds.contains(id) && schedule.dates.contains(id)){
                result.taskIds.insert(id);queue.append(id);
            }
        };
        for(auto [id,span]:schedule.dates.asKeyValueRange())
            if(span.finish==schedule.objectives.subsetFinish)include(id);
        while(!queue.isEmpty()){
            auto id=queue.takeLast();
            for(const auto &cause:schedule.causes.value(id)){
                if(!cause.binding)continue;
                for(int pred:cause.blockers){
                    if(cause.code=="FS")result.processLinks.insert({pred,id});
                    else result.drivingLinks.insert({pred,id,cause.code=="CAPACITY"?"resource":
                        cause.code=="ACTIVATION"?"availability":cause.spaceId?"space":"material"});
                    include(pred);
                }
                if(cause.eventId){
                    result.drivingLinks.insert({cause.eventId,id,"release"});
                    include(cause.eventId);
                }
            }
        }
        for(int id:result.taskIds.values()){
            while(parents.contains(id) && !result.taskIds.contains(parents[id])){
                id=parents[id];result.taskIds.insert(id);
            }
        }
        return result;
    }
    // Compatibility only for callers providing bare spans, without a solve result.
    QMap<int,Activity> byId; QSet<int> parents,leaves,dated;
    for (const auto &task:tasks) {byId[task.id]=task;if(task.parentId) parents.insert(*task.parentId);}
    for (const auto &task:tasks) if (!parents.contains(task.id)) {
        leaves.insert(task.id);if(schedule.dates.contains(task.id)) dated.insert(task.id);
    }
    if (dated.isEmpty()) return result;
    QMap<int,QVector<Dependency>> incoming;
    for (const auto &d:dependencies) if (leaves.contains(d.predecessor) && leaves.contains(d.successor)) incoming[d.successor].append(d);
    QMap<int,QVector<Resource>> selected;
    QMap<int,QVector<int>> resourceTasks,resourceIncoming,availabilityIncoming;
    for (int id:dated) {
        if(schedule.actuals.value(id).status==ExecutionStatus::Completed)continue;
        QMap<int,Resource> resources;
        for (const auto &r:taskResources(byId[id])) resources[r.id]=r;
        if (byId[id].assignedCrew && byId[id].assignedCrew->enabled &&
            schedule.crewAssignments.value(id,byId[id].assignedCrew->id)==byId[id].assignedCrew->id) resources[byId[id].assignedCrew->id]=*byId[id].assignedCrew;
        selected[id]=resources.values();
        for (auto it=resources.cbegin();it!=resources.cend();++it)
            if (it->capacity<=1 && it->dailyCapacity.isEmpty() && it->demand>0) resourceTasks[it.key()].append(id);
    }
    QSet<QPair<int,int>> resourcePairs;
    for (auto [resource,ids]:resourceTasks.asKeyValueRange()) {
        auto key=[&](int id){auto span=schedule.dates[id];return std::tuple(span.start,span.finish,id);};
        std::sort(ids.begin(),ids.end(),[&](int a,int b){return key(a)<key(b);});
        for (qsizetype i=1;i<ids.size();++i) {
            int pred=ids[i-1],succ=ids[i];auto pair=qMakePair(pred,succ);
            if (resourcePairs.contains(pair)) continue;
            auto activityCalendar=resourceCalendar(calendar,selected[succ]);
            if (byId[succ].assignedCrew && crewMaxDailyHours) activityCalendar=activityCalendar.limitedDailyHours(std::min(*crewMaxDailyHours,activityCalendar.dailyMinutes()/60.0));
            auto required=schedule.dates[pred].finish;
            auto successorStart=schedule.dates[succ].start;
            if(schedule.occupancy.contains(pred) || schedule.occupancy.contains(succ)){
                const auto left=schedule.occupancy.value(pred).value(resource);
                const auto right=schedule.occupancy.value(succ).value(resource);
                if(left.isEmpty() || right.isEmpty())continue;
                required=left.last().finish;successorStart=right.first().start;
            }
            if (usesWorkCalendar(byId[succ],activityCalendar)) required=activityCalendar.nextWorkTime(required);
            if (std::abs(required.msecsTo(successorStart))<=60000) {resourcePairs.insert(pair);resourceIncoming[succ].append(pred);}
        }
    }
    for (auto it=selected.cbegin();it!=selected.cend();++it) {
        int succ=it.key();auto activityCalendar=resourceCalendar(calendar,it.value());
        for (const auto &r:it.value()) if (r.activationEventId) {
            int pred=*r.activationEventId;
            if (!dated.contains(pred) || pred==succ) continue;
            auto required=schedule.dates[pred].finish;
            auto successorStart=schedule.dates[succ].start;
            const auto occupancy=schedule.occupancy.value(succ).value(r.id);
            if(!occupancy.isEmpty())successorStart=occupancy.first().start;
            if (usesWorkCalendar(byId[succ],activityCalendar)) required=activityCalendar.nextWorkTime(required);
            if (std::abs(required.msecsTo(successorStart))<=60000) availabilityIncoming[succ].append(pred);
        }
    }
    QDateTime projectFinish;
    for (int id:dated) if (!projectFinish.isValid() || schedule.dates[id].finish>projectFinish) projectFinish=schedule.dates[id].finish;
    QVector<int> pending;
    for (int id:dated) if (std::abs(schedule.dates[id].finish.msecsTo(projectFinish))<=60000) {result.taskIds.insert(id);pending.append(id);}
    auto include=[&](int pred){if (!result.taskIds.contains(pred)) {result.taskIds.insert(pred);pending.append(pred);}};
    while (!pending.isEmpty()) {
        int succ=pending.takeFirst();const auto &successor=byId[succ];auto successorStart=schedule.dates[succ].start;
        for (const auto &d:incoming[succ]) {
            if (!schedule.dates.contains(d.predecessor)) continue;
            auto pred=schedule.dates[d.predecessor];
            auto raw=pred.finish;
            raw=d.calendar==LagCalendar::Workday?calendar.addMilliseconds(raw,qRound64(d.lagDays*calendar.dailyMinutes()*60000)):raw.addMSecs(qRound64(d.lagDays*86400000));
            auto required=usesWorkCalendar(successor,calendar)?calendar.nextWorkTime(raw):raw;
            if (std::abs(required.msecsTo(successorStart))>60000) continue;
            result.processLinks.insert({d.predecessor,succ});include(d.predecessor);
        }
        for (int pred:resourceIncoming[succ]) {result.drivingLinks.insert({pred,succ,QStringLiteral("resource")});include(pred);}
        for (int pred:availabilityIncoming[succ]) {result.drivingLinks.insert({pred,succ,QStringLiteral("availability")});include(pred);}
    }
    const auto criticalLeaves=result.taskIds;
    for (int id:criticalLeaves) {
        QSet<int> seen;auto parent=byId[id].parentId;
        while(parent) {
            if (seen.contains(*parent) || !byId.contains(*parent)) throw std::invalid_argument("关键路径任务层级无效");
            seen.insert(*parent);result.taskIds.insert(*parent);parent=byId[*parent].parentId;
        }
    }
    return result;
}
}
