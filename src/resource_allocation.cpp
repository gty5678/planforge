#include <set>
#include <cmath>
#include <limits>
#include "engine_profile.h"
#include "planforge/resource_allocation.h"
#include <algorithm>
#include <stdexcept>
#include "constraint_math.h"

namespace pf {
QVector<Span> occupancyIntervals(const Resource &resource,Span span,const QVector<Span> &work,QDateTime retainedFrom){
    if(resource.occupancy==OccupancyMode::ProductiveTime)return work;
    if(resource.occupancy==OccupancyMode::StartPhase || resource.occupancy==OccupancyMode::FinishPhase){
        if(resource.occupancy==OccupancyMode::StartPhase && retainedFrom.isValid())return {};
        qint64 seconds=qint64(resource.phaseMinutes)*60;
        if(seconds<=0 || span.start.secsTo(span.finish)<seconds)throw std::invalid_argument("首尾占用分钟必须为正且不超过活动跨度");
        if(resource.occupancy==OccupancyMode::StartPhase){
            span.finish=span.start.addSecs(seconds);
        }else span.start=span.finish.addSecs(-seconds);
        return {span};
    }
    if(resource.occupancy==OccupancyMode::UntilReleaseEvent){
        if(!resource.releaseAt.isValid() || resource.releaseAt<span.finish)return {};
        span.finish=resource.releaseAt;
    }else if(resource.occupancy!=OccupancyMode::FullActivitySpan)throw std::invalid_argument("资源占用模式无效");
    if(retainedFrom.isValid() && resource.type!=ResourceType::Crew)span.start=retainedFrom;
    return span.start<span.finish?QVector<Span>{span}:QVector<Span>{};
}
bool usesWorkCalendar(const Activity &task,const WorkCalendar &calendar) {
    if(usesProduction(task.production.mode))return true;
    if(task.production.mode==DurationMode::Physical)return task.noisy && !calendar.ignoreNoiseRestrictions;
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
        if (task.independentCrew && resource.type==ResourceType::Crew) continue;
        if (resource.type==ResourceType::Access && task.type!=ActivityType::Logistics) {
            if (task.spatialOccupancy==SpatialOccupancy::Normal) resource.demand=0;
            else if (task.spatialOccupancy==SpatialOccupancy::Close) resource.demand=resource.capacity;
            else resource.demand=std::max(0.0,task.trafficReduction);
        }
        selected.append(resource);
    }
    return selected;
}
// Occupancy is half-open. Midnight belongs to the next day.
QDateTime closureEnd(const Resource &r,Span part){
    if(r.type!=ResourceType::Equipment || part.start>=part.finish)return {};
    const auto &days=r.availabilityExceptions;
    for(auto it=days.lowerBound(part.start.date());it!=days.end() && civil(it.key(),QTime(0,0))<part.finish;++it)
        if(!it.value())return civil(it.key().addDays(1),QTime(0,0));
    return {};
}
WorkCalendar resourceCalendar(const WorkCalendar &calendar,const QVector<Resource> &resources,QSet<QString> *names) {
    WorkCalendar result=calendar;
    for (const auto &r:resources) {
        // Equipment phase windows are checked against actual occupancy below.
        if(r.type==ResourceType::Equipment && r.occupancy!=OccupancyMode::ProductiveTime)continue;
        for (auto it=r.availabilityExceptions.cbegin();it!=r.availabilityExceptions.cend();++it) {
            bool before=result.isWorkingDay(it.key());
            result.exceptions[it.key()]=before && it.value();
            if (before && !it.value() && names) names->insert(r.name);
        }
    }
    return result;
}
QVector<Allocation> capacityBlockers(const QVector<Allocation> &allocations,const Span &span,double demand,double capacity,const WorkCalendar *control) {
    if(engine::profile)++engine::profile->queries;
    if(allocations.isEmpty() || span.finish<=span.start || demand<=0)return {};
    QVector<Allocation> overlaps;
    for(qsizetype i=0;i<allocations.size();++i){
        if(control && i%128==0)control->poll();
        const auto &a=allocations[i];
        if(a.start<span.finish && span.start<a.finish && a.start<a.finish)overlaps.append(a);
    }
    if(engine::profile)engine::profile->overlaps+=overlaps.size();
    if(overlaps.isEmpty())return {};
    if(overlaps.size()==1)return constraint::above(overlaps.first().demand+demand,capacity)?overlaps:QVector<Allocation>{};
    struct Endpoint {QDateTime time;qsizetype index;bool begin;};
    QVector<Endpoint> events;
    events.reserve(2*overlaps.size());
    double magnitude=demand;
    bool integral=std::trunc(demand)==demand;
    for(qsizetype i=0;i<overlaps.size();++i){
        if(control && i%128==0)control->poll();
        const auto &a=overlaps[i];
        integral=integral && std::trunc(a.demand)==a.demand;
        magnitude+=a.demand;
        events.append({std::max(a.start,span.start),i,true});
        events.append({std::min(a.finish,span.finish),i,false});
    }
    // Demands are nonnegative. Summing all overlaps in allocation order
    // bounds every active subset, including its sequential rounding.
    if(!constraint::above(magnitude,capacity))return {};
    std::sort(events.begin(),events.end(),[](const Endpoint &a,const Endpoint &b){return a.time<b.time;});
    std::set<qsizetype> active;
    double total=demand;
    // Only near the rounding boundary can delta order change the decision.
    // Positive integer sums below 2^53 are exact in any endpoint order.
    const double error=integral && magnitude<0x1p53?0:8*std::numeric_limits<double>::epsilon()*magnitude*events.size();
    for(qsizetype i=0;i<events.size();){
        const auto time=events[i].time;
        do {
            if(control && i%128==0)control->poll();
            const auto &e=events[i++];
            if(e.begin)active.insert(e.index);else active.erase(e.index);
            const double amount=overlaps[e.index].demand;
            total+=e.begin?amount:-amount;
        }while(i<events.size() && events[i].time==time);
        if(i==events.size() || !constraint::above(total,capacity-error))continue;
        // Return every blocker in allocation order, including simultaneous starts.
        QVector<Allocation> blockers;
        double exact=demand,scale=demand;
        for(auto j:active){
            if(control && blockers.size()%128==0)control->poll();
            exact+=overlaps[j].demand;
            scale+=overlaps[j].demand;
            blockers.append(overlaps[j]);
        }
        if(constraint::above(exact,capacity,scale))return blockers;
    }
    return {};
}

namespace {
bool diagnostic(const Resource &resource,const ScheduleOptions &options){
    return options.resourceLevelingMode==ResourceLevelingMode::AllowOverload && resource.type!=ResourceType::Access && resource.type!=ResourceType::Workface;
}
struct CapacityConflict {
    QDateTime retry;
    QVector<int> blockers;
    Span window;
    double available=0;
};

std::optional<CapacityConflict> dailyCapacityConflict(const Resource &resource,
    const QVector<Allocation> &allocations, const Span &span,const WorkCalendar &calendar) {
    auto nextOverride=resource.dailyCapacity.lowerBound(span.start.date());
    for (auto start=span.start;start<span.finish;) {
        calendar.poll();
        const bool overridden=nextOverride!=resource.dailyCapacity.cend() && nextOverride.key()==start.date();
        const double capacity=overridden?nextOverride.value():resource.capacity;
        QDateTime boundary;
        if (overridden) {
            boundary=civil(start.date().addDays(1),QTime(0,0));
            ++nextOverride;
        } else if (nextOverride!=resource.dailyCapacity.cend()) {
            boundary=civil(nextOverride.key(),QTime(0,0));
        }

        const auto finish=boundary.isValid()?std::min(span.finish,boundary):span.finish;
        if(constraint::above(resource.demand,capacity))return CapacityConflict{boundary,{},{start,finish},capacity};
        const auto blockers=capacityBlockers(allocations,{start,finish},resource.demand,capacity,&calendar);
        if (!blockers.isEmpty()) {
            auto retry=boundary;
            for (const auto &blocker:blockers) {
                // An unresolved release holds the resource until an unknown time.
                // Only a known future capacity boundary can make it usable again.
                if (blocker.open) continue;
                if (!retry.isValid() || blocker.finish<retry) retry=blocker.finish;
            }
            CapacityConflict conflict{retry,{},{start,std::min(retry,finish)},capacity};
            for(const auto &blocker:blockers){
                conflict.available-=blocker.demand;
                conflict.blockers.append(blocker.taskId);
                conflict.window.start=std::max(conflict.window.start,blocker.start);
            }
            return conflict;
        }
        start=finish;
    }
    return std::nullopt;
}
// FinishPhase is measured backwards in wall minutes from the work finish.
// Invert the work calendar only after adding that offset to the release time.
QDateTime advance(const Activity &task,const Resource &r,QDateTime retry,const WorkCalendar &calendar){
    if(r.occupancy!=OccupancyMode::FinishPhase)return retry;
    auto target=retry.addSecs(qint64(r.phaseMinutes)*60);
    if(!usesWorkCalendar(task,calendar))return target.addSecs(-qint64(task.durationMinutes)*60);
    auto start=calendar.subtractMinutes(target,task.durationMinutes);
    // At a session boundary the inverse can land on the preceding plateau.
    if(calendar.addMinutes(start,task.durationMinutes)<target)start=calendar.nextWorkTime(start.addMSecs(1));
    return start;
}
}

ResourceSlot earliestResourceSlot(const WorkCalendar &calendar,const Activity &task,QDateTime logicalStart,
    const QVector<Resource> &resources,const Allocations &allocations,const ScheduleOptions &options) {
    engine::Phase phase(&engine::Profile::slot);
    ResourceSlot result;
    if (task.durationMinutes>0) for (const auto &r:resources) {
        if(task.execution.actualStart.isValid() && r.occupancy==OccupancyMode::StartPhase)continue;
        if(!constraint::above(r.demand,r.capacity))continue;
        double maximum=r.capacity;
        for(int overrideCapacity:r.dailyCapacity)maximum=std::max(maximum,double(overrideCapacity));
        if(!constraint::above(r.demand,maximum))continue;
        if (diagnostic(r,options)) result.overloaded.insert(r.name);
        else {
            result.capacityExceeded.insert(r.name);
            ScheduleConflict gap{"DEMAND_EXCEEDS_CAPACITY",r.id,{},{}};
            gap.required=r.demand;gap.available=maximum;
            result.conflicts.append(gap);
        }
    }
    if (!result.capacityExceeded.isEmpty()) return result;
    QSet<QString> restricted;
    auto activityCalendar=resourceCalendar(calendar,resources,&restricted);
    const Resource *crew=nullptr;
    for (const auto &r:resources) if (r.type==ResourceType::Crew) {crew=&r;break;}
    if (crew && options.crewMaxDailyHours)
        activityCalendar=activityCalendar.limitedDailyHours(std::min(*options.crewMaxDailyHours,activityCalendar.dailyMinutes()/60.0));
    const bool continuousCrew=crew && !usesWorkCalendar(task,activityCalendar);
    if(continuousCrew){
        // An elapsed activity cannot be split over lunch to satisfy a crew limit.
        qint64 longest=0;
        QTime previous;
        qint64 contiguous=0;
        for(auto [begin,end]:activityCalendar.sessions){
            if(previous!=begin)contiguous=0;
            contiguous+=begin.msecsTo(end);previous=end;
            longest=std::max(longest,contiguous);
        }
        if(60000LL*task.durationMinutes>longest){
            result.unavailable=true;
            result.conflicts.append({"CREW_CONTINUOUS_WINDOW",crew->id,{},{}});
            return result;
        }
    }
    auto start=logicalStart;
    if (usesWorkCalendar(task,activityCalendar)) {
        if (!restricted.isEmpty() && activityCalendar.nextWorkTime(start)!=calendar.nextWorkTime(start)) result.calendarDelayed.unite(restricted);
        start=activityCalendar.nextWorkTime(start);
    }
    while (true) {
        calendar.poll();
        if(continuousCrew)start=activityCalendar.nextWorkTime(start);
        result.dates=finishForTask(task,start,activityCalendar);
        calendar.poll(result.dates.finish.date());
        if(continuousCrew){
            auto end=start;
            for(auto part:activityCalendar.intervals(start,result.dates.finish)){
                if(part.start!=end)break;
                end=part.finish;
            }
            if(end<result.dates.finish){
                start=activityCalendar.nextWorkTime(end);
                ScheduleConflict c{"CREW_CALENDAR",crew->id,{}, {end,start}};
                c.readyAt=start;
                result.conditions.append(c);
                result.calendarDelayed.insert(crew->name);
                continue;
            }
        }
        if (crew && options.crewMaxConsecutiveDays>0) {
            QSet<QDate> existing,candidate;
            auto priorCalendar=resourceCalendar(calendar,{*crew});
            if(options.crewMaxDailyHours)priorCalendar=priorCalendar.limitedDailyHours(std::min(*options.crewMaxDailyHours,priorCalendar.dailyMinutes()/60.0));
            for (const auto &a:allocations.value(crew->id)) {
                calendar.poll();
                const auto intervals=a.productiveIntervals.isEmpty()?priorCalendar.intervals(a.start,a.finish):a.productiveIntervals;
                for (const auto &interval:intervals)if(interval.finish>interval.start)
                    for(auto day=interval.start.date();civil(day,QTime(0,0))<interval.finish;day=day.addDays(1)){
                        calendar.poll();existing.insert(day);
                    }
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
                ScheduleConflict rest{"CREW_REST",crew->id,{},
                    {civil(violation,QTime(0,0)),civil(violation.addDays(1),QTime(0,0))}};
                if(result.dates.start.date()==violation)rest.readyAt=activityCalendar.nextWorkTime(result.dates.start);
                result.conditions.append(rest);
                result.calendarDelayed.insert(crew->name+QStringLiteral("连续工作上限")); continue;
            }
        }
        if (!restricted.isEmpty()) {
            auto base=finishForTask(task,start,calendar);
            if (result.dates.start!=base.start || result.dates.finish!=base.finish) result.calendarDelayed.unite(restricted);
        }
        QVector<QDateTime> finishes;
        QSet<QString> overloads;
        QVector<Span> work;
        if(task.type!=ActivityType::Milestone)
            work=usesWorkCalendar(task,activityCalendar)?activityCalendar.intervals(result.dates.start,result.dates.finish):QVector<Span>{result.dates};
        for(const auto &resource:resources){
            calendar.poll();
            const auto retainedFrom=task.execution.actualStart.isValid()?civil(options.statusDate,calendar.sessions.first().first):QDateTime();
            if(resource.occupancy==OccupancyMode::StartPhase && retainedFrom.isValid())continue;
            const auto occupied=occupancyIntervals(resource,result.dates,work,retainedFrom);
            const auto &prior=allocations.value(resource.id);
            for(const auto &part:occupied){
                auto open=resource.activationAt;
                if(resource.availableFrom.isValid())open=std::max(open,civil(resource.availableFrom,QTime(0,0)));
                if(part.start<open){
                    auto next=advance(task,resource,open,activityCalendar);
                    ScheduleConflict gate{"RESOURCE_AVAILABLE",resource.id,{},part};
                    gate.releaseAt=open;gate.readyAt=next;
                    if(resource.activationAt==open && resource.activationEventId){
                        gate.code="ACTIVATION";gate.blockers.append(*resource.activationEventId);
                    }
                    if(next<=result.dates.start){result.conflicts.append(gate);result.unavailable=true;return result;}
                    result.conditions.append(gate);
                    finishes.append(next);
                    break;
                }
                if(auto reopen=closureEnd(resource,part);reopen.isValid()){
                    result.calendarDelayed.insert(resource.name);
                    auto next=advance(task,resource,reopen,activityCalendar);
                    if(next<=result.dates.start || part.start<result.dates.start ||
                       (retainedFrom.isValid() && (resource.occupancy==OccupancyMode::FullActivitySpan ||
                                                   resource.occupancy==OccupancyMode::UntilReleaseEvent))){
                        result.conflicts.append({"RESOURCE_CALENDAR",resource.id,{},part});
                        result.unavailable=true;
                        return result;
                    }
                    finishes.append(next);
                    break;
                }
                auto conflict=dailyCapacityConflict(resource,prior,part,calendar);
                if(!conflict)continue;
                if(diagnostic(resource,options))overloads.insert(resource.name);
                else {
                    result.conflicts.append({"CAPACITY",resource.id,conflict->blockers,conflict->window});
                    auto &cause=result.conflicts.last();
                    cause.required=resource.demand;cause.available=conflict->available;
                    cause.releaseAt=conflict->retry;
                    if(!conflict->retry.isValid()){
                        result.capacityExceeded.insert(resource.name);return result;
                    }
                    auto next=advance(task,resource,conflict->retry,activityCalendar);
                    if(next<=result.dates.start){result.unavailable=true;return result;}
                    cause.readyAt=next;
                    result.delayed.insert(resource.name);finishes.append(next);
                }
                break;
            }
        }
        if(finishes.isEmpty()){
            for(auto &cause:result.conflicts)
                if(cause.readyAt.isValid() && (continuousCrew || usesWorkCalendar(task,activityCalendar)))
                    cause.readyAt=activityCalendar.nextWorkTime(cause.readyAt);
            if(result.dates.start>logicalStart && (continuousCrew || usesWorkCalendar(task,activityCalendar))){
                auto ready=activityCalendar.nextWorkTime(logicalStart);
                if(ready>logicalStart){
                    bool identified=false;
                    for(const auto &r:resources){
                        auto single=resourceCalendar(calendar,{r});
                        if(r.type==ResourceType::Crew && options.crewMaxDailyHours)
                            single=single.limitedDailyHours(*options.crewMaxDailyHours);
                        auto next=single.nextWorkTime(logicalStart);
                        if(next<=calendar.nextWorkTime(logicalStart))continue;
                        ScheduleConflict c{r.type==ResourceType::Crew?"CREW_CALENDAR":"RESOURCE_CALENDAR",r.id,{}, {logicalStart,next}};
                        c.readyAt=next;
                        result.conditions.append(c);
                        identified|=next==ready;
                    }
                    if(!identified){
                        ScheduleConflict c{"WORK_CALENDAR",0,{}, {logicalStart,ready}};
                        c.readyAt=ready;
                        result.conditions.append(c);
                    }
                }
            }
            result.overloaded.unite(overloads);result.productiveIntervals=std::move(work);
            return result;
        }
        if(engine::profile)++engine::profile->jumps;
        start=*std::min_element(finishes.begin(),finishes.end());
        if (usesWorkCalendar(task,activityCalendar)) start=activityCalendar.nextWorkTime(start);
    }
}
}
