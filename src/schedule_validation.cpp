#include "engine_profile.h"
#include "planforge/scheduler.h"
#include "planforge/resource_allocation.h"
#include "planforge/site_conditions.h"
#include <algorithm>
#include <limits>
#include "constraint_math.h"

namespace pf {
namespace {
using Loads=QMap<int,QMap<QDateTime,constraint::Sum>>;
// Sweep independent actual and forecast ledgers. A historical overload by
// itself is never a forecast violation, including when there is no data date.
void checkCapacities(Loads &planned,const Loads &actual,const QMap<int,Resource> &pool,
                     const ScheduleOptions &options,ScheduleResult &result,QStringList &relaxed,const WorkCalendar &calendar){
    qsizetype steps=0;
    auto checkpoint=[&]{
        if(steps++%128)return;
        if(engine::profile && engine::profile->capacityValidationCheckpoint)
            engine::profile->capacityValidationCheckpoint();
        calendar.poll();
    };
    auto finiteOrMax=[](double value){
        return std::isfinite(value)?value:std::numeric_limits<double>::max();
    };
    for(auto it=actual.cbegin();it!=actual.cend();++it){checkpoint();planned[it.key()];}
    for(auto [id,changes]:planned.asKeyValueRange()){
        const auto resource=pool.value(id);
        const auto facts=actual.value(id);
        for(auto it=facts.cbegin();it!=facts.cend();++it){checkpoint();changes[it.key()];}
        for(auto it=resource.dailyCapacity.cbegin();it!=resource.dailyCapacity.cend();++it){
            checkpoint();
            auto day=it.key();
            changes[civil(day,QTime(0,0))];changes[civil(day.addDays(1),QTime(0,0))];
        }
        // Compensated sweep: released history cancels exactly instead of
        // leaving a growing scale that could mask a later real overload.
        constraint::Sum used,recorded;bool past=false,future=false;
        for(auto [time,delta]:changes.asKeyValueRange()){
            checkpoint();
            const auto fact=facts.value(time);
            used.add(delta);
            recorded.add(fact);
            double limit=resource.dailyCapacity.contains(time.date())?resource.dailyCapacity[time.date()]:resource.capacity;
            auto message=time.toString(Qt::ISODate)+" 超出容量："+resource.name;
            auto record=[&](CauseMap &issues,double demand,QString source){
                ScheduleConflict c{"CAPACITY_EXCEEDED",id,{}, {time,{}}};
                c.required=finiteOrMax(demand);c.available=limit;c.source=source;
                issues[0].append(c);
            };
            if(!past && constraint::above(recorded.value(),limit)){
                record(result.factIssues,recorded.value(),"fact");
                result.historicalConflicts[0]<<message;past=true;
            }
            if(future || !constraint::positive(used.value()))continue;
            constraint::Sum total=used;total.add(recorded);
            if(!constraint::above(total.value(),limit))continue;
            future=true;
            record(result.hardIssues,total.value(),"forecast");
            if(options.resourceLevelingMode==ResourceLevelingMode::AllowOverload &&
               resource.type!=ResourceType::Access && resource.type!=ResourceType::Workface)relaxed<<message;
            else result.violations[0]<<message;
        }
    }
}
bool inWindow(const Resource &r,Span part,const ScheduleResult &result){
    if(closureEnd(r,part).isValid() || !r.enabled || part.start.date()<r.availableFrom ||
       (r.availableUntil.isValid() && part.finish>civil(r.availableUntil.addDays(1),QTime(0,0))))return false;
    if(r.activationEventId && (!result.dates.contains(*r.activationEventId) || part.start<result.dates[*r.activationEventId].finish))return false;
    return !r.deactivationEventId || (result.dates.contains(*r.deactivationEventId) && part.finish<=result.dates[*r.deactivationEventId].start);
}
// Deliberately do not call the allocator's interval builder.
QVector<Span> expected(const Resource &r,Span span,const QVector<Span> &work,QDateTime floor){
    switch(r.occupancy){
    case OccupancyMode::ProductiveTime:return work;
    case OccupancyMode::StartPhase:
        if(floor.isValid())return {};
        return {{span.start,span.start.addSecs(60LL*r.phaseMinutes)}};
    case OccupancyMode::FinishPhase:return {{span.finish.addSecs(-60LL*r.phaseMinutes),span.finish}};
    case OccupancyMode::UntilReleaseEvent:span.finish=r.releaseAt;break;
    case OccupancyMode::FullActivitySpan:break;
    }
    if(floor.isValid() && r.type!=ResourceType::Crew)span.start=floor;
    return span.finish>span.start?QVector<Span>{span}:QVector<Span>{};
}
}
void SchedulingEngine::validate(const ScheduleModel &input,const ScheduleOptions &options,ScheduleResult &result){
    auto model=normalize(input,options);
    result.factIssues.clear();result.hardIssues.clear();
    result.violations.clear();result.historicalConflicts.clear();
    auto violation=[&](int id,QString code,QString message,int resource=0,Span window={}){
        result.hardIssues[id].append({code,resource,{},window});
        result.violations[id].append(message);
    };
    auto history=[&](int id,QString code,QString message,int resource=0,Span window={}){
        ScheduleConflict c{code,resource,{},window};
        c.source="fact";
        result.factIssues[id].append(c);
        result.historicalConflicts[id].append(message);
    };
    QMap<int,Resource> equipment;
    if(model.availableResources)for(const auto &r:*model.availableResources)equipment.insert(r.id,r);
    QMap<int,int> expectedMethods,factsByTask;
    for(auto &a:model.tasks){
        model.calendar.poll();
        if(a.methods.isEmpty())continue;
        if(a.actualMethod)factsByTask[a.id]=a.actualMethod;
        int id=a.actualMethod;
        if(result.forecast.contains(a.id)){
            id=result.methods.value(a.id);
            expectedMethods[a.id]=id;
            if(!a.methods.contains(id) || (a.actualMethod && a.actualMethod!=id) ||
               (a.selection.policy==ModePolicy::Locked && a.selection.method!=id)){
                violation(a.id,"INVALID_METHOD","未选施工方式或违反方式约束");
                continue;
            }
            const auto effective=effectiveActivity(a,id,equipment);
            const MethodParameters parameters{forecastMinutes(effective).value_or(0),effective.trade,
                effective.production.unitsPerCrewHour,effective.production.efficiency};
            if(result.effectiveMethods.value(a.id)!=parameters ||
               result.remainingMinutes.value(a.id,-1)!=forecastMinutes(effective).value_or(-1))
                violation(a.id,"METHOD_DURATION","方式有效工时与剩余分钟不一致");
            for(const auto &q:a.methods[id].requirements)if(!equipment.value(q.resourceId).enabled)
                violation(a.id,"RESOURCE_DISABLED","方式设备停用",q.resourceId);
        }
        if(id)a=effectiveActivity(a,id,equipment);
    }
    if(expectedMethods!=result.methods || factsByTask!=result.actualMethods ||
       expectedMethods.keys()!=result.effectiveMethods.keys() || expectedMethods.keys()!=result.methodSources.keys())
        violation(0,"METHOD_MISMATCH","施工方式与排程或实绩不一致");
    const auto &calendar=model.calendar;
    const auto boundary=civil(options.statusDate,calendar.sessions.first().first);
    QMap<int,Activity> tasks;QMap<int,Resource> pool;QSet<int> parents;
    for(const auto &task:model.tasks){
        tasks.insert(task.id,task);if(task.parentId)parents.insert(*task.parentId);
        for(const auto &resource:task.resources)pool.insert(resource.id,resource);
    }
    if(model.availableResources)for(const auto &resource:*model.availableResources)pool.insert(resource.id,resource);
    QMap<int,QVector<int>> children;
    QMap<int,ActivityExecution> actuals;
    for(const auto &a:model.tasks){
        if(a.parentId)children[*a.parentId].append(a.id);
        if(a.execution.status!=ExecutionStatus::Unknown)actuals[a.id]=a.execution;
    }
    if(actuals!=result.actuals)violation(0,"ACTUAL_MUTATED","现场记录被改写");
    auto checkKeys=[&](const auto &map){
        for(int id:map.keys())if(!tasks.contains(id))violation(id,"TASK_UNKNOWN","结果包含未知任务");
    };
    checkKeys(result.dates);checkKeys(result.forecast);checkKeys(result.occupancy);checkKeys(result.reservations);
    checkKeys(result.pending);checkKeys(result.crewAssignments);checkKeys(result.productiveIntervals);
    for(int id:result.pendingTaskIds)if(!tasks.contains(id) || parents.contains(id))violation(id,"PENDING_NOT_LEAF","待排集合包含非末级任务");
    for(const auto &a:model.tasks){
        const int id=a.id;
        const bool dated=result.dates.contains(id),summary=parents.contains(id);
        const bool pending=!dated && a.execution.status!=ExecutionStatus::Cancelled;
        if(result.pending.contains(id)!=pending || result.pendingTaskIds.contains(id)!=(pending && !summary))
            violation(id,"PENDING_MISMATCH","待排投影不一致");
        if(summary){
            Span aggregate;bool complete=true;
            for(int child:children[id]){
                if(tasks[child].execution.status==ExecutionStatus::Cancelled)continue;
                if(!result.dates.contains(child)){complete=false;break;}
                auto part=result.dates[child];
                if(!aggregate.start.isValid() || part.start<aggregate.start)aggregate.start=part.start;
                aggregate.finish=std::max(aggregate.finish,part.finish);
            }
            if(dated!=(complete && aggregate.start.isValid()) || (dated && aggregate!=result.dates[id]))
                violation(id,"SUMMARY_MISMATCH","汇总投影不一致");
        }
        const bool predicted=dated && !summary && a.execution.status!=ExecutionStatus::Completed && a.eventStatus!=EventStatus::Occurred;
        const bool work=predicted && a.type!=ActivityType::Milestone;
        if(result.forecast.contains(id)!=predicted || result.crewAssignments.contains(id)!=(work && a.needsSharedCrew()) ||
           (!work && (!result.productiveIntervals.value(id).isEmpty() || result.reservations.contains(id))) ||
           (!work && a.execution.status!=ExecutionStatus::Completed && result.occupancy.contains(id)))
            violation(id,"RESULT_KIND_MISMATCH","预测记录与任务类型不一致");
    }
    for(int id:result.impossible.values()){
        bool proof=false;
        const auto task=tasks.value(id);
        if(!task.methods.isEmpty()){
            bool alternative=false;
            for(int method:task.methods.keys()){
                if(task.selection.policy==ModePolicy::Locked && task.selection.method!=method)continue;
                bool gap=false;
                for(const auto &r:effectiveActivity(task,method,equipment).resources){
                    double cap=r.capacity;
                    for(int n:r.dailyCapacity)cap=std::max(cap,double(n));
                    if(constraint::above(r.demand,cap))gap=true;
                }
                proof|=gap;alternative|=!gap;
            }
            if(alternative && proof)result.impossible.remove(id);
        }
        for(const auto &r:taskResources(tasks.value(id))){
            double cap=r.capacity;for(int n:r.dailyCapacity)cap=std::max(cap,double(n));
            if(constraint::above(r.demand,cap))proof=true;
        }
        if(!proof || !result.pendingTaskIds.contains(id))violation(id,"PROOF_MISSING","缺少不可行证据");
    }
    QSet<int> hasPredecessor;
    for(const auto &link:model.dependencies){
        calendar.poll();
        hasPredecessor.insert(link.successor);
        const auto &task=tasks[link.successor];
        const auto actual=task.eventStatus==EventStatus::Occurred?task.eventTime:task.execution.actualStart;
        auto required=result.dates.value(link.predecessor).finish;
        if(required.isValid())required=constraint::applyLag(link,required,calendar);
        if(actual.isValid() && (!required.isValid() || actual<required || result.forecast.contains(link.predecessor)))
        {
            ScheduleConflict c{"HISTORICAL_FS",0,{link.predecessor},{actual,required}};
            c.source="fact";result.factIssues[task.id].append(c);
            result.historicalConflicts[task.id]<<"实际发生时前置未确认满足";
        }
        if(result.dates.contains(task.id) && task.execution.status!=ExecutionStatus::Completed && task.eventStatus!=EventStatus::Occurred &&
           (!required.isValid() || result.dates[task.id].start<required)){
            result.hardIssues[task.id].append({"FS_VIOLATION",0,{link.predecessor},{result.dates[task.id].start,required}});
            result.violations[task.id]<<"违反 FS 约束";
        }
    }
    Loads loads,actualLoads;
    QSet<int> unresolvedHolds;
    for(const auto &a:model.tasks){
        if(parents.contains(a.id) || a.execution.status==ExecutionStatus::Cancelled)continue;
        for(const auto &r:taskResources(a)){
            const bool retained=a.execution.status==ExecutionStatus::InProgress || a.execution.status==ExecutionStatus::Suspended;
            const bool openRelease=r.occupancy==OccupancyMode::UntilReleaseEvent && !result.dates.contains(*r.releaseEventId);
            if(openRelease || (retained && !result.dates.contains(a.id) && r.occupancy==OccupancyMode::FullActivitySpan))
                unresolvedHolds.insert(r.id);
        }
    }
    QMap<int,QSet<QDate>> actualDays,forecastDays;
    qsizetype segments=0;
    for(const auto &task:model.tasks){
        calendar.poll();
        int id=task.id;if(parents.contains(id))continue;
        const auto &facts=task.execution;const auto span=result.dates.value(id);
        auto actual=facts.actualOccupancy;
        if(facts.actualCrewId)actual[*facts.actualCrewId]=facts.actualWorkIntervals;
        for(auto entry=actual.cbegin();entry!=actual.cend();++entry){
            const auto resource=pool.value(entry.key());
            if(!pool.contains(entry.key()))history(id,"ACTUAL_RESOURCE_MISSING","实际资源已不存在",entry.key());
            for(const auto &part:entry.value()){
                if(segments++%128==0)calendar.poll();
                auto &timeline=actualLoads[entry.key()];double amount=facts.actualDemand.value(entry.key(),1);
                timeline[part.start].add(amount);timeline[part.finish].add(-amount);
                if(!inWindow(resource,part,result))
                    history(id,"ACTUAL_RESOURCE_WINDOW","实际占用超出当前有效期："+resource.name,resource.id,part);
                if(resource.type==ResourceType::Crew)for(auto day=part.start.date();day<=part.finish.addMSecs(-1).date();day=day.addDays(1)){
                    calendar.poll();actualDays[entry.key()].insert(day);
                }
            }
        }
        if(facts.status==ExecutionStatus::Completed || task.eventStatus==EventStatus::Occurred){
            auto start=facts.status==ExecutionStatus::Completed?facts.actualStart:task.eventTime;
            if(span.start!=start || span.finish!=(facts.status==ExecutionStatus::Completed?facts.actualFinish:start))violation(id,"ACTUAL_DATE_CHANGED","实际日期被改写",0,span);
            if(boundary.isValid() && span.finish>boundary)history(id,"FACT_AFTER_BOUNDARY","事实晚于基准时刻",0,span);
            QMap<int,QVector<Span>> continuation;
            for(const auto &resource:taskResources(task))if(resource.occupancy==OccupancyMode::UntilReleaseEvent && facts.actualOccupancy.contains(resource.id)){
                const auto release=result.dates.value(resource.releaseEventId.value_or(-1)).finish;
                const auto from=boundary.isValid()?boundary:facts.actualFinish;
                if(!release.isValid())history(id,"ACTUAL_RELEASE_UNKNOWN","实际资源尚未确认释放",resource.id);
                else if(release<facts.actualFinish)history(id,"ACTUAL_RELEASE_EARLY","释放早于实际完工",resource.id);
                if(release>from){
                    if(!inWindow(resource,{from,release},result))violation(id,"CONTINUATION_WINDOW","延续占用超出有效期",resource.id,Span{from,release});
                    continuation[resource.id]={{from,release}};
                    const auto amount=facts.actualDemand.value(resource.id,resource.demand);
                    loads[resource.id][from].add(amount);loads[resource.id][release].add(-amount);
                }
            }
            if(result.occupancy.value(id)!=continuation)violation(id,"CONTINUATION_MISMATCH","历史延续占用不一致");
            continue;
        }
        if(!result.dates.contains(id)){
            if(facts.status!=ExecutionStatus::Cancelled && !result.pendingTaskIds.contains(id))violation(id,"FORECAST_MISSING","缺少预测且未标明待排");
            continue;
        }
        if((facts.status==ExecutionStatus::Suspended && !facts.resumeAt.isValid()) ||
           (facts.actualStart.isValid() && !boundary.isValid()))violation(id,"REMAINING_BOUNDARY_UNKNOWN","剩余工作缺少基准或复工时刻");
        if(!result.forecast.contains(id) || result.forecast[id]!=span || result.pendingTaskIds.contains(id))violation(id,"FORECAST_MISMATCH","预测投影不一致");
        if(!hasPredecessor.contains(id) && !task.earliestStart.isValid() && task.eventStatus==EventStatus::Derived){
            const auto origin=usesWorkCalendar(task,calendar) && task.type!=ActivityType::Milestone?
                calendar.nextWorkTime(model.projectStart):model.projectStart;
            if(span.start<origin)violation(id,"BEFORE_PROJECT","早于计划起点",0,span);
        }
        if(task.earliestStart.isValid() && span.start<task.earliestStart)violation(id,"BEFORE_EARLIEST","早于最早开始限制",0,span);
        if(!span.start.isValid() || span.finish<span.start || span.start<boundary || span.start<facts.resumeAt || facts.status==ExecutionStatus::Cancelled)
            violation(id,"FACT_BOUNDARY","预测越过事实边界",0,span);
        if(task.type==ActivityType::Milestone){
            if(span.start!=span.finish || task.eventStatus==EventStatus::Pending || (task.eventStatus==EventStatus::Planned && span.start!=task.eventTime))violation(id,"EVENT_DATE","事件预测无效",0,span);
            continue;
        }
        QVector<Resource> resources;
        for(const auto &resource:taskResources(task))if(resource.type!=ResourceType::Crew)resources.append(resource);
        if(task.needsSharedCrew()){
            auto crew=pool.value(result.crewAssignments.value(id,-1));
            if(crew.type!=ResourceType::Crew || !crew.skills.contains(task.trade))violation(id,"CREW_SKILL","班组能力不符",crew.id);
            crew.occupancy=task.crewOccupancy;resources.append(crew);
        }
        auto working=resourceCalendar(calendar,resources);
        if(task.needsSharedCrew() && options.crewMaxDailyHours)working=working.limitedDailyHours(std::min(*options.crewMaxDailyHours,working.dailyMinutes()/60.0));
        const auto intervals=result.productiveIntervals.value(id);qint64 total=0;auto cursor=span.start;
        if(intervals.isEmpty() || intervals.first().start!=span.start)violation(id,"WORK_START","预测开始与工作记录不符",0,span);
        for(const auto &part:intervals){
            if(!part.start.isValid() || part.start<cursor || part.finish<=part.start || part.finish>span.finish){
                violation(id,"WORK_WINDOW","工作区间越界",0,part);continue;
            }
            if(!usesWorkCalendar(task,working) && part.start!=cursor)violation(id,"ELAPSED_INTERRUPTION","自然工期不可中断",0,part);
            if(task.needsSharedCrew() || usesWorkCalendar(task,working)){
                if(result.crewAssignments.contains(id))forecastDays[result.crewAssignments[id]].insert(part.start.date());
                qint64 allowed=0;for(const auto &piece:working.intervals(part.start,part.finish))allowed+=piece.start.msecsTo(piece.finish);
                if(allowed!=part.start.msecsTo(part.finish))violation(id,"WORK_CALENDAR","违反工作日历",result.crewAssignments.value(id),part);
            }
            total+=part.start.msecsTo(part.finish);cursor=part.finish;
        }
        if(total!=qint64(forecastMinutes(task).value_or(-1))*60000 || cursor!=span.finish)violation(id,"WORK_DURATION","有效工时不符",0,span);
        if(result.occupancy.value(id).size()!=resources.size())violation(id,"RESOURCE_COUNT","占用资源数量不一致");
        for(auto resource:resources){
            if(resource.occupancy==OccupancyMode::UntilReleaseEvent){
                resource.releaseAt=result.dates.value(resource.releaseEventId.value_or(-1)).finish;
                if(!resource.releaseAt.isValid() || resource.releaseAt<span.finish)violation(id,"RELEASE_INVALID","释放事件无效",resource.id,span);
            }
            if(((resource.occupancy==OccupancyMode::StartPhase && !facts.actualStart.isValid()) || resource.occupancy==OccupancyMode::FinishPhase) &&
               span.start.secsTo(span.finish)<60LL*resource.phaseMinutes)violation(id,"PHASE_LENGTH","阶段长于任务跨度",resource.id,span);
            auto &timeline=loads[resource.id];
            auto occupied=expected(resource,span,intervals,facts.actualStart.isValid()?boundary:QDateTime());
            if(!result.occupancy.value(id).contains(resource.id) || result.occupancy.value(id).value(resource.id)!=occupied)
                violation(id,"OCCUPANCY_MISMATCH","资源占用记录不一致",resource.id,span);
            for(const auto &part:occupied){
                if(segments++%128==0)calendar.poll();
                if(resource.demand>0 && unresolvedHolds.contains(resource.id))violation(id,"RELEASE_UNKNOWN","存在未确认释放的资源",resource.id,part);
                if(!inWindow(resource,part,result))violation(id,"RESOURCE_WINDOW","资源有效期或事件冲突："+resource.name,resource.id,part);
                timeline[part.start].add(resource.demand);timeline[part.finish].add(-resource.demand);
            }
        }
    }
    QStringList relaxed;
    checkCapacities(loads,actualLoads,pool,options,result,relaxed,calendar);
    if(options.crewMaxConsecutiveDays>0)for(auto crew=forecastDays.cbegin();crew!=forecastDays.cend();++crew){
        auto days=(crew.value()|actualDays.value(crew.key())).values();std::sort(days.begin(),days.end());
        int streak=0;QDate previous;
        for(auto day:days){
            if(segments++%128==0)calendar.poll();
            streak=previous.addDays(1)==day?streak+1:1;previous=day;
            if(streak>options.crewMaxConsecutiveDays && crew->contains(day)){violation(0,"CREW_STREAK","班组连续工作超限："+pool[crew.key()].name,crew.key());break;}
        }
    }
    auditSite(model,result);
    auditStock(model,options,result);
    for(const auto &issue:result.historicalConflicts.value(0))result.siteTimeline<<"历史异常："+issue;
    result.status=!result.violations.isEmpty()?ScheduleStatus::Invalid:
        !result.impossible.isEmpty()?ScheduleStatus::Infeasible:
        options.resourceLevelingMode==ResourceLevelingMode::AllowOverload?ScheduleStatus::Diagnostic:
        result.pendingTaskIds.isEmpty()?ScheduleStatus::Feasible:ScheduleStatus::Partial;
    if(!relaxed.isEmpty())result.violations[0]+=relaxed;
}
}
