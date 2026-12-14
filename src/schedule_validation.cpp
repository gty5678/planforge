#include "planforge/scheduler.h"
#include "planforge/resource_allocation.h"
#include "planforge/site_conditions.h"
#include <algorithm>

namespace pf {
namespace {
using Loads=QMap<int,QMap<QDateTime,double>>;
void checkCapacities(Loads &loads,const QMap<int,Resource> &pool,QMap<int,QStringList> &issues){
    for(auto it=loads.begin();it!=loads.end();++it){
        const auto resource=pool.value(it.key());double used=0;
        for(auto day=resource.dailyCapacity.cbegin();day!=resource.dailyCapacity.cend();++day){
            it.value()[civil(day.key(),QTime(0,0))]+=0;it.value()[civil(day.key().addDays(1),QTime(0,0))]+=0;
        }
        for(auto point=it->cbegin();point!=it->cend();++point){
            used+=point.value();const auto date=point.key().date();
            double limit=resource.dailyCapacity.contains(date)?resource.dailyCapacity[date]:resource.capacity;
            if(used>limit+1e-9){issues[0]<<point.key().toString(Qt::ISODate)+" 超出容量："+resource.name;break;}
        }
    }
}
}
void SchedulingEngine::validate(const ScheduleModel &model,const ScheduleOptions &options,ScheduleResult &result){
    result.violations.clear();result.historicalConflicts.clear();
    const auto &calendar=model.calendar;
    const auto boundary=civil(options.statusDate,calendar.sessions.first().first);
    QMap<int,Activity> tasks;QMap<int,Resource> pool;QSet<int> parents;
    for(const auto &task:model.tasks){
        tasks.insert(task.id,task);if(task.parentId)parents.insert(*task.parentId);
        for(const auto &resource:task.resources)pool.insert(resource.id,resource);
    }
    if(model.availableResources)for(const auto &resource:*model.availableResources)pool.insert(resource.id,resource);
    for(const auto &link:model.dependencies){
        const auto &task=tasks[link.successor];
        const auto actual=task.eventStatus==EventStatus::Occurred?task.eventTime:task.execution.actualStart;
        auto required=result.dates.value(link.predecessor).finish;
        if(required.isValid())required=link.calendar==LagCalendar::Workday?
            calendar.addMilliseconds(required,qRound64(link.lagDays*calendar.dailyMinutes()*60000)):required.addMSecs(qRound64(link.lagDays*86400000));
        if(actual.isValid() && (!required.isValid() || actual<required || result.forecast.contains(link.predecessor)))
            result.historicalConflicts[task.id]<<"实际发生时前置未确认满足";
        if(result.dates.contains(task.id) && task.execution.status!=ExecutionStatus::Completed && task.eventStatus!=EventStatus::Occurred &&
           (!required.isValid() || result.dates[task.id].start<required))result.violations[task.id]<<"违反 FS 约束";
    }
    Loads loads,actualLoads;
    QMap<int,QSet<QDate>> actualDays,forecastDays;
    for(const auto &task:model.tasks){
        int id=task.id;if(parents.contains(id))continue;
        const auto &facts=task.execution;const auto span=result.dates.value(id);
        auto actual=facts.actualOccupancy;
        if(facts.actualCrewId)actual[*facts.actualCrewId]=facts.actualWorkIntervals;
        for(auto entry=actual.cbegin();entry!=actual.cend();++entry){
            const auto resource=pool.value(entry.key());
            if(!pool.contains(entry.key()))result.historicalConflicts[id]<<"实际资源已不存在";
            for(const auto &part:entry.value()){
                auto &timeline=actualLoads[entry.key()];timeline[part.start]+=1;timeline[part.finish]-=1;
                if(part.start.date()<resource.availableFrom || (resource.availableUntil.isValid() && part.finish>civil(resource.availableUntil.addDays(1),QTime(0,0))))
                    result.historicalConflicts[id]<<"实际占用超出当前有效期："+resource.name;
                if(resource.type==ResourceType::Crew)for(auto day=part.start.date();day<=part.finish.addMSecs(-1).date();day=day.addDays(1))actualDays[entry.key()].insert(day);
            }
        }
        if(facts.status==ExecutionStatus::Completed || task.eventStatus==EventStatus::Occurred){
            auto start=facts.status==ExecutionStatus::Completed?facts.actualStart:task.eventTime;
            if(span.start!=start || span.finish!=(facts.status==ExecutionStatus::Completed?facts.actualFinish:start))result.violations[id]<<"实际日期被改写";
            if(boundary.isValid() && span.finish>boundary)result.historicalConflicts[id]<<"事实晚于基准时刻";
            for(const auto &resource:taskResources(task))if(resource.occupancy==OccupancyMode::UntilReleaseEvent && facts.actualOccupancy.contains(resource.id)){
                const auto release=result.dates.value(resource.releaseEventId.value_or(-1)).finish;
                const auto from=boundary.isValid()?boundary:facts.actualFinish;
                if(release>from){loads[resource.id][from]+=resource.demand;loads[resource.id][release]-=resource.demand;}
            }
            continue;
        }
        if(!result.dates.contains(id)){
            if(facts.status!=ExecutionStatus::Cancelled && !result.pendingTaskIds.contains(id))result.violations[id]<<"缺少预测且未标明待排";
            continue;
        }
        if(!result.forecast.contains(id) || result.forecast[id]!=span || result.pendingTaskIds.contains(id))result.violations[id]<<"预测投影不一致";
        if(task.earliestStart.isValid() && span.start<task.earliestStart)result.violations[id]<<"早于最早开始限制";
        if(!span.start.isValid() || span.finish<span.start || span.start<boundary || span.start<facts.resumeAt || facts.status==ExecutionStatus::Cancelled)
            result.violations[id]<<"预测越过事实边界";
        if(task.type==ActivityType::Milestone){
            if(span.start!=span.finish || task.eventStatus==EventStatus::Pending || (task.eventStatus==EventStatus::Planned && span.start!=task.eventTime))result.violations[id]<<"事件预测无效";
            continue;
        }
        QVector<Resource> resources;
        for(const auto &resource:taskResources(task))if(resource.type!=ResourceType::Crew)resources.append(resource);
        if(task.needsSharedCrew()){
            auto crew=pool.value(result.crewAssignments.value(id,-1));
            if(crew.type!=ResourceType::Crew || !crew.skills.contains(task.trade))result.violations[id]<<"班组能力不符";
            crew.occupancy=task.crewOccupancy;resources.append(crew);
        }
        auto working=resourceCalendar(calendar,resources);
        if(task.needsSharedCrew() && options.crewMaxDailyHours)working=working.limitedDailyHours(std::min(*options.crewMaxDailyHours,working.dailyMinutes()/60.0));
        const auto intervals=result.productiveIntervals.value(id);qint64 total=0;auto cursor=span.start;
        if(intervals.isEmpty() || intervals.first().start!=span.start)result.violations[id]<<"预测开始与工作记录不符";
        for(const auto &part:intervals){
            if(part.start<cursor || part.finish<=part.start || part.finish>span.finish)result.violations[id]<<"工作区间越界";
            if(usesWorkCalendar(task,working)){
                if(result.crewAssignments.contains(id))forecastDays[result.crewAssignments[id]].insert(part.start.date());
                qint64 allowed=0;for(const auto &piece:working.intervals(part.start,part.finish))allowed+=piece.start.msecsTo(piece.finish);
                if(allowed!=part.start.msecsTo(part.finish))result.violations[id]<<"违反工作日历";
            }
            total+=part.start.msecsTo(part.finish);cursor=part.finish;
        }
        if(total!=qint64(forecastMinutes(task).value_or(-1))*60000 || cursor!=span.finish)result.violations[id]<<"有效工时不符";
        for(auto resource:resources){
            if(resource.occupancy==OccupancyMode::UntilReleaseEvent){
                resource.releaseAt=result.dates.value(resource.releaseEventId.value_or(-1)).finish;
                if(!resource.releaseAt.isValid() || resource.releaseAt<span.finish)result.violations[id]<<"释放事件无效";
            }
            if(!resource.enabled || span.start.date()<resource.availableFrom || (resource.availableUntil.isValid() && span.finish>civil(resource.availableUntil.addDays(1),QTime(0,0))) ||
               (resource.activationEventId && (!result.dates.contains(*resource.activationEventId) || span.start<result.dates[*resource.activationEventId].finish)) ||
               (resource.deactivationEventId && (!result.dates.contains(*resource.deactivationEventId) || span.finish>result.dates[*resource.deactivationEventId].start)))
                result.violations[id]<<"资源有效期或事件冲突："+resource.name;
            auto &timeline=loads[resource.id];
            auto occupied=occupancyIntervals(resource,span,intervals,facts.actualStart.isValid()?boundary:QDateTime());
            if(result.occupancy.value(id).value(resource.id)!=occupied)result.violations[id]<<"资源占用记录不一致";
            for(const auto &part:occupied){
                if((resource.availableUntil.isValid() && part.finish>civil(resource.availableUntil.addDays(1),QTime(0,0))) ||
                    (resource.deactivationEventId && part.finish>result.dates.value(*resource.deactivationEventId).start))result.violations[id]<<"占用越过资源关闭时刻";
                timeline[part.start]+=resource.demand;timeline[part.finish]-=resource.demand;
            }
        }
    }
    checkCapacities(loads,pool,result.violations);checkCapacities(actualLoads,pool,result.historicalConflicts);
    if(options.crewMaxConsecutiveDays>0)for(auto crew=forecastDays.cbegin();crew!=forecastDays.cend();++crew){
        auto days=(crew.value()|actualDays.value(crew.key())).values();std::sort(days.begin(),days.end());
        int streak=0;QDate previous;
        for(auto day:days){
            streak=previous.addDays(1)==day?streak+1:1;previous=day;
            if(streak>options.crewMaxConsecutiveDays && crew->contains(day)){result.violations[0]<<"班组连续工作超限："+pool[crew.key()].name;break;}
        }
    }
    auditSite(model,result);
    auditStock(model,options,result);
    for(const auto &issue:result.historicalConflicts.value(0))result.siteTimeline<<"历史异常："+issue;
    result.status=options.resourceLevelingMode==ResourceLevelingMode::AllowOverload?ScheduleStatus::Diagnostic:
        !result.violations.isEmpty()?ScheduleStatus::Invalid:!result.impossible.isEmpty()?ScheduleStatus::Infeasible:
        result.pendingTaskIds.isEmpty()?ScheduleStatus::Feasible:ScheduleStatus::Partial;
}
}
