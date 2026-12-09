#include "planforge/resource_allocation.h"
#include <algorithm>
#include <stdexcept>

namespace pf {
bool usesWorkCalendar(const Activity &task,const WorkCalendar &calendar) {
    return task.calendar!=CalendarType::Elapsed || (task.noisy && !calendar.ignoreNoiseRestrictions);
}
Span finishForTask(const Activity &task,QDateTime start,const WorkCalendar &calendar) {
    if (!usesWorkCalendar(task,calendar)) return {start,start.addSecs(qint64(task.durationMinutes)*60)};
    start=calendar.nextWorkTime(start);
    return {start,calendar.addMinutes(start,task.durationMinutes)};
}
QVector<Resource> taskResources(const Activity &task) {
    QVector<Resource> selected;
    for (auto resource:task.resources) {
        if (!resource.enabled || (task.independentCrew && resource.type==ResourceType::Crew)) continue;
        if (resource.type==ResourceType::Access && task.type!=ActivityType::Logistics) {
            if (task.spatialOccupancy==SpatialOccupancy::Normal) resource.demand=0;
            else if (task.spatialOccupancy==SpatialOccupancy::Close) resource.demand=resource.capacity;
            else resource.demand=std::max(0.0,task.trafficReduction);
        }
        selected.append(resource);
    }
    return selected;
}
WorkCalendar resourceCalendar(const WorkCalendar &calendar,const QVector<Resource> &resources,QSet<QString> *names) {
    WorkCalendar result=calendar;
    for (const auto &r:resources) for (auto it=r.availabilityExceptions.cbegin();it!=r.availabilityExceptions.cend();++it) {
        bool before=result.isWorkingDay(it.key());
        result.exceptions[it.key()]=before && it.value();
        if (before && !it.value() && names) names->insert(r.name);
    }
    return result;
}
QVector<Allocation> capacityBlockers(const QVector<Allocation> &allocations,const Span &span,double demand,double capacity) {
    QVector<Allocation> overlaps;
    QSet<QDateTime> points{span.start,span.finish};
    for (const auto &a:allocations) if (a.start<span.finish && span.start<a.finish) {
        overlaps.append(a); points.insert(std::max(span.start,a.start)); points.insert(std::min(span.finish,a.finish));
    }
    auto sorted=points.values(); std::sort(sorted.begin(),sorted.end());
    for (qsizetype i=1;i<sorted.size();++i) {
        if (sorted[i]<=sorted[i-1]) continue;
        QVector<Allocation> active; double total=demand;
        for (const auto &a:overlaps) if (a.start<sorted[i] && sorted[i-1]<a.finish) {active.append(a);total+=a.demand;}
        if (total>capacity+1e-9) return active;
    }
    return {};
}

namespace {
struct CapacityConflict {
    bool demandExceedsCapacity;
    QDateTime retry;
};

std::optional<CapacityConflict> dailyCapacityConflict(const Resource &resource,
    const QVector<Allocation> &allocations, const Span &span) {
    auto nextOverride=resource.dailyCapacity.lowerBound(span.start.date());
    for (auto start=span.start;start<span.finish;) {
        const bool overridden=nextOverride!=resource.dailyCapacity.cend() && nextOverride.key()==start.date();
        const double capacity=overridden?nextOverride.value():resource.capacity;
        QDateTime boundary;
        if (overridden) {
            boundary=civil(start.date().addDays(1),QTime(0,0));
            ++nextOverride;
        } else if (nextOverride!=resource.dailyCapacity.cend()) {
            boundary=civil(nextOverride.key(),QTime(0,0));
        }

        if (resource.demand>capacity+1e-9) return CapacityConflict{true,boundary};
        const auto finish=boundary.isValid()?std::min(span.finish,boundary):span.finish;
        const auto blockers=capacityBlockers(allocations,{start,finish},resource.demand,capacity);
        if (!blockers.isEmpty()) {
            auto retry=boundary;
            for (const auto &blocker:blockers) {
                if (!retry.isValid() || blocker.finish<retry) retry=blocker.finish;
            }
            return CapacityConflict{false,retry};
        }
        start=finish;
    }
    return std::nullopt;
}
}

ResourceSlot earliestResourceSlot(const WorkCalendar &calendar,const Activity &task,QDateTime logicalStart,
    const QVector<Resource> &resources,const Allocations &allocations,const ScheduleOptions &options) {
    ResourceSlot result;
    if (task.durationMinutes>0) for (const auto &r:resources) {
        if (!r.dailyCapacity.isEmpty() || r.demand<=r.capacity+1e-9) continue;
        if (options.resourceLevelingMode==ResourceLevelingMode::AllowOverload) result.overloaded.insert(r.name);
        else result.capacityExceeded.insert(r.name);
    }
    if (!result.capacityExceeded.isEmpty()) return result;
    QSet<QString> restricted;
    auto activityCalendar=resourceCalendar(calendar,resources,&restricted);
    const Resource *crew=nullptr;
    for (const auto &r:resources) if (r.type==ResourceType::Crew) {crew=&r;break;}
    if (crew && options.crewMaxDailyHours)
        activityCalendar=activityCalendar.limitedDailyHours(std::min(*options.crewMaxDailyHours,activityCalendar.dailyMinutes()/60.0));
    auto start=logicalStart;
    if (usesWorkCalendar(task,activityCalendar)) {
        if (!restricted.isEmpty() && activityCalendar.nextWorkTime(start)!=calendar.nextWorkTime(start)) result.calendarDelayed.unite(restricted);
        start=activityCalendar.nextWorkTime(start);
    }
    while (true) {
        result.dates=finishForTask(task,start,activityCalendar);
        if (crew && options.crewMaxConsecutiveDays>0 && usesWorkCalendar(task,activityCalendar)) {
            QSet<QDate> existing,candidate;
            auto priorCalendar=resourceCalendar(calendar,{*crew});
            if(options.crewMaxDailyHours)priorCalendar=priorCalendar.limitedDailyHours(std::min(*options.crewMaxDailyHours,priorCalendar.dailyMinutes()/60.0));
            for (const auto &a:allocations.value(crew->id)) {
                const auto intervals=a.productiveIntervals.isEmpty()?priorCalendar.intervals(a.start,a.finish):a.productiveIntervals;
                for (const auto &interval:intervals)if(interval.finish>interval.start)
                    for(auto day=interval.start.date();civil(day,QTime(0,0))<interval.finish;day=day.addDays(1))existing.insert(day);
            }
            for (const auto &interval:activityCalendar.intervals(result.dates.start,result.dates.finish)) candidate.insert(interval.start.date());
            auto dates=(existing|candidate).values(); std::sort(dates.begin(),dates.end());
            int streak=0; QDate previous,violation;QVector<QDate> run;
            for (auto date:dates) {
                streak=previous.isValid() && date==previous.addDays(1)?streak+1:1;
                if(streak==1)run.clear();run.append(date);
                if (streak>options.crewMaxConsecutiveDays) {
                    // Backfilling can make a later, already allocated day violate the
                    // limit. Only new candidate days can become rest days here.
                    for(auto it=run.crbegin();it!=run.crend();++it)if(candidate.contains(*it) && !existing.contains(*it)){violation=*it;break;}
                    if(violation.isValid())break;
                }
                previous=date;
            }
            if (violation.isValid()) {
                activityCalendar.exceptions[violation]=false;
                result.calendarDelayed.insert(crew->name+QStringLiteral("连续工作上限")); continue;
            }
        }
        if (!restricted.isEmpty()) {
            auto base=finishForTask(task,start,calendar);
            if (result.dates.start!=base.start || result.dates.finish!=base.finish) result.calendarDelayed.unite(restricted);
        }
        QVector<QDateTime> finishes;
        QSet<QString> dailyOverloads;
        std::optional<QVector<Span>> productive;
        for (const auto &r:resources) {
            if (!r.dailyCapacity.isEmpty()) {
                if (!productive) {
                    productive=usesWorkCalendar(task,activityCalendar)
                        ? activityCalendar.intervals(result.dates.start,result.dates.finish) : QVector<Span>{result.dates};
                }
                QVector<Allocation> occupied;
                for (const auto &allocation:allocations.value(r.id)) {
                    if (allocation.start>=result.dates.finish || result.dates.start>=allocation.finish) continue;
                    if (allocation.productiveIntervals.isEmpty()) occupied.append(allocation);
                    else for (const auto &interval:allocation.productiveIntervals) {
                        if (interval.start<result.dates.finish && result.dates.start<interval.finish)
                            occupied.append({interval.start,interval.finish,allocation.demand,allocation.taskId});
                    }
                }
                std::optional<CapacityConflict> conflict;
                for (const auto &interval:*productive) {
                    conflict=dailyCapacityConflict(r,occupied,interval);
                    if (conflict) break;
                }
                if (!conflict) continue;
                if (options.resourceLevelingMode==ResourceLevelingMode::AllowOverload) {
                    dailyOverloads.insert(r.name);
                } else if (!conflict->retry.isValid() && conflict->demandExceedsCapacity) {
                    result.capacityExceeded.insert(r.name);
                    return result;
                } else {
                    result.delayed.insert(r.name);
                    finishes.append(conflict->retry);
                }
                continue;
            }
            auto blockers=capacityBlockers(allocations.value(r.id),result.dates,r.demand,r.capacity);
            if (blockers.isEmpty()) continue;
            if (options.resourceLevelingMode==ResourceLevelingMode::AllowOverload) result.overloaded.insert(r.name);
            else {
                result.delayed.insert(r.name);
                for (const auto &a:blockers) if (a.finish>result.dates.start) finishes.append(a.finish);
            }
        }
        if (finishes.isEmpty()) {
            result.overloaded.unite(dailyOverloads);
            if (productive) result.productiveIntervals=std::move(*productive);
            else result.productiveIntervals=usesWorkCalendar(task,activityCalendar)
                ? activityCalendar.intervals(result.dates.start,result.dates.finish) : QVector<Span>{result.dates};
            return result;
        }
        start=*std::min_element(finishes.begin(),finishes.end());
        if (usesWorkCalendar(task,activityCalendar)) start=activityCalendar.nextWorkTime(start);
    }
}
}
