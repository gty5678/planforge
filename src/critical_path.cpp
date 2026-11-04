#include "planforge/scheduler.h"
#include "planforge/resource_allocation.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace pf {
CriticalPathResult criticalPath(const QVector<Activity> &tasks,const QVector<Dependency> &dependencies,
    const ScheduleResult &schedule,const WorkCalendar &calendar,std::optional<double> crewMaxDailyHours) {
    CriticalPathResult result;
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
        QMap<int,Resource> resources;
        for (const auto &r:taskResources(byId[id])) resources[r.id]=r;
        if (byId[id].assignedCrew && byId[id].assignedCrew->enabled) resources[byId[id].assignedCrew->id]=*byId[id].assignedCrew;
        selected[id]=resources.values();
        for (auto it=resources.cbegin();it!=resources.cend();++it) if (it->capacity<=1 && it->demand>0) resourceTasks[it.key()].append(id);
    }
    QSet<QPair<int,int>> resourcePairs;
    for (auto ids:resourceTasks) {
        auto key=[&](int id){auto span=schedule.dates[id];return std::tuple(span.start,span.finish,id);};
        std::sort(ids.begin(),ids.end(),[&](int a,int b){return key(a)<key(b);});
        for (qsizetype i=1;i<ids.size();++i) {
            int pred=ids[i-1],succ=ids[i];auto pair=qMakePair(pred,succ);
            if (resourcePairs.contains(pair)) continue;
            auto activityCalendar=resourceCalendar(calendar,selected[succ]);
            if (byId[succ].assignedCrew && crewMaxDailyHours) activityCalendar=activityCalendar.limitedDailyHours(std::min(*crewMaxDailyHours,activityCalendar.dailyMinutes()/60.0));
            auto required=schedule.dates[pred].finish;
            if (usesWorkCalendar(byId[succ],activityCalendar)) required=activityCalendar.nextWorkTime(required);
            if (std::abs(required.msecsTo(schedule.dates[succ].start))<=60000) {resourcePairs.insert(pair);resourceIncoming[succ].append(pred);}
        }
    }
    for (auto it=selected.cbegin();it!=selected.cend();++it) {
        int succ=it.key();auto activityCalendar=resourceCalendar(calendar,it.value());
        for (const auto &r:it.value()) if (r.activationEventId) {
            int pred=*r.activationEventId;
            if (!dated.contains(pred) || pred==succ) continue;
            auto required=schedule.dates[pred].finish;
            if (usesWorkCalendar(byId[succ],activityCalendar)) required=activityCalendar.nextWorkTime(required);
            if (std::abs(required.msecsTo(schedule.dates[succ].start))<=60000) availabilityIncoming[succ].append(pred);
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
            auto raw=(d.type==RelationType::FS || d.type==RelationType::FF)?pred.finish:pred.start;
            raw=d.calendar==LagCalendar::Workday?calendar.addMilliseconds(raw,qRound64(d.lagDays*calendar.dailyMinutes()*60000)):raw.addMSecs(qRound64(d.lagDays*86400000));
            auto required=(d.type==RelationType::FF || d.type==RelationType::SF)?startForFinish(successor,raw,calendar):(usesWorkCalendar(successor,calendar)?calendar.nextWorkTime(raw):raw);
            if (std::abs(required.msecsTo(successorStart))>60000) continue;
            result.processLinks.insert({d.predecessor,succ,token(d.type)});include(d.predecessor);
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
