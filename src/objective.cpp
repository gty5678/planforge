#include "engine_internal.h"
#include "planforge/resource_allocation.h"
#include <algorithm>

namespace pf::engine {
// Positive IDs are physical workfaces. Negative IDs are a disjoint WBS proxy.
int location(const Activity &task){
    int face=0;
    for(const auto &r:task.resources)
        if(r.servesAsWorkface() && (!face || r.id<face))face=r.id;
    return face?face:-task.parentId.value_or(0);
}

ObjectiveValues evaluate(const Compiled &g,const ScheduleOptions &options,const ScheduleResult &r){
    ObjectiveValues v;
    QMap<int,QVector<QPair<QDateTime,int>>> assignments;
    for(int id:g.leafOrder){
        const auto &task=g.byId[id];
        if(task.execution.status==ExecutionStatus::Cancelled)continue;
        if(!r.dates.contains(id)){
            ++v.pending;
            v.pendingPenalty+=qint64(task.priority);
            continue;
        }
        const auto dates=r.dates[id];
        ++v.scheduled;
        v.subsetFinish=std::max(v.subsetFinish,dates.finish);
        if(!r.forecast.contains(id))continue;
        if(task.previousDates){
            v.startDeviationMs=v.startDeviationMs.value_or(0)+qAbs(task.previousDates->start.msecsTo(dates.start));
            v.finishDeviationMs=v.finishDeviationMs.value_or(0)+qAbs(task.previousDates->finish.msecsTo(dates.finish));
        }
        if(!r.crewAssignments.contains(id))continue;
        const int crew=r.crewAssignments[id];
        if(task.previousCrewId)v.crewChanges=v.crewChanges.value_or(0)+(crew!=*task.previousCrewId);
        assignments[crew].append({dates.start,id});
    }
    if(r.isComplete() && !v.pending)v.finish=v.subsetFinish;
    if(options.requiredFinish.isValid() && v.finish.isValid())
        v.lateDays=std::max<qint64>(0,options.requiredFinish.daysTo(v.finish.date()));

    for(auto [crew,jobs]:assignments.asKeyValueRange()){
        std::sort(jobs.begin(),jobs.end());
        int last=0;
        QVector<Span> work;
        for(auto [start,id]:jobs){
            Q_UNUSED(start);
            int place=location(g.byId[id]);
            if(last && place && last!=place)++v.switches;
            v.locationProxy|=place<=0;
            // Without location data, count handovers along same-trade FS edges.
            if(!place)for(const auto &d:g.incoming.value(id)){
                auto pred=d.predecessor;
                if(g.byId[pred].trade==g.byId[id].trade && r.crewAssignments.contains(pred) &&
                   r.crewAssignments[pred]!=crew)++v.switches;
            }
            last=place;
            work+=r.productiveIntervals.value(id);
        }
        auto calendar=resourceCalendar(g.model.calendar,{g.resources.value(crew)});
        if(options.crewMaxDailyHours)calendar=calendar.limitedDailyHours(*options.crewMaxDailyHours);
        std::sort(work.begin(),work.end(),[](Span a,Span b){return a.start<b.start;});
        // A full consecutive-day streak forces the following day off.
        if(options.crewMaxConsecutiveDays>0){
            QSet<QDate> worked;
            for(auto part:work)worked.insert(part.start.date());
            for(const auto &fact:r.actuals)if(fact.actualCrewId==crew)
                for(auto part:fact.actualWorkIntervals)
                    for(auto day=part.start.date();day<=part.finish.addMSecs(-1).date();day=day.addDays(1)){
                        calendar.poll();worked.insert(day);
                    }
            auto days=worked.values();std::sort(days.begin(),days.end());
            QDate previous;
            int streak=0;
            for(auto date:days){
                streak=previous.isValid() && date==previous.addDays(1)?streak+1:1;
                if(streak>=options.crewMaxConsecutiveDays)calendar.exceptions[date.addDays(1)]=false;
                previous=date;
            }
        }
        QDateTime end;
        qint64 idle=0;
        for(const auto &part:work){
            if(end.isValid() && end<part.start)
                for(const auto &gap:calendar.intervals(end,part.start))idle+=gap.start.msecsTo(gap.finish);
            end=std::max(end,part.finish);
        }
        if(!work.isEmpty())v.crewIdleMs=v.crewIdleMs.value_or(0)+idle;
    }
    return v;
}

bool better(const ScheduleResult &a,const ScheduleResult &b,OptimizationGoal goal){
    auto rank=[](ScheduleStatus s){
        switch(s){
        case ScheduleStatus::Feasible:return 0;
        case ScheduleStatus::Partial:return 1;
        case ScheduleStatus::Infeasible:return 2;
        case ScheduleStatus::Diagnostic:return 3;
        default:return 4;
        }
    };
    if(rank(a.status)!=rank(b.status))return rank(a.status)<rank(b.status);
    if(rank(a.status)==4)return false;
    const auto &x=a.objectives,&y=b.objectives;
    if(x.pending!=y.pending)return x.pending<y.pending;
    if(x.pendingPenalty!=y.pendingPenalty)return x.pendingPenalty<y.pendingPenalty;
    // For equally important but different scopes, keep the first verified plan.
    if(a.pendingTaskIds!=b.pendingTaskIds)return false;
    if(goal==OptimizationGoal::Stable){
        if(x.startDeviationMs && y.startDeviationMs && x.finishDeviationMs && y.finishDeviationMs){
            auto left=*x.startDeviationMs+*x.finishDeviationMs,right=*y.startDeviationMs+*y.finishDeviationMs;
            if(left!=right)return left<right;
        }
        if(x.crewChanges && y.crewChanges && x.crewChanges!=y.crewChanges)return *x.crewChanges<*y.crewChanges;
    }
    if(goal==OptimizationGoal::Continuity && x.switches!=y.switches)return x.switches<y.switches;
    if(x.subsetFinish.isValid() && y.subsetFinish.isValid() && x.subsetFinish!=y.subsetFinish)
        return x.subsetFinish<y.subsetFinish;
    if(x.switches!=y.switches)return x.switches<y.switches;
    if(x.crewIdleMs!=y.crewIdleMs)return x.crewIdleMs && y.crewIdleMs && *x.crewIdleMs<*y.crewIdleMs;
    if(x.subsetFinish!=y.subsetFinish)return false;
    if(goal==OptimizationGoal::Stable && (x.startDeviationMs.has_value()!=y.startDeviationMs.has_value() ||
       x.finishDeviationMs.has_value()!=y.finishDeviationMs.has_value() || x.crewChanges!=y.crewChanges))return false;
    return a.preferences>b.preferences;
}
}
