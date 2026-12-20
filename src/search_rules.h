#pragma once
#include <climits>
#include <limits>
#include "engine_internal.h"
#include "planforge/resource_allocation.h"

namespace pf::engine {
inline double scarcity(const Activity &a,const QMap<int,Resource> &pool){
    double score=0;
    for(const auto &r:a.resources){
        double cap=r.capacity;
        for(int daily:r.dailyCapacity)cap=std::max(cap,double(daily));
        score+=cap>0?r.demand/cap:1e6;
        if(r.deactivationEventId || r.availableUntil.isValid())score+=2;
    }
    if(a.needsSharedCrew()){
        int count=0;
        for(const auto &r:pool)
            if(r.type==ResourceType::Crew && r.enabled && r.skills.contains(a.trade))++count;
        score+=count?1./count:1e6;
    }
    return score;
}

struct SearchRules {
    QString route;
    QMap<ReadyRule,QMap<int,double>> ranks;
    QMap<int,qint64> slack;
    QDateTime bound;
    SearchRules(const Compiled &g,const ScheduleOptions &o,bool modes){
        const auto &m=g.model;
        const auto &cal=m.calendar;
        bool continuous=true;
        if(modes)route="mode";
        else if(o.statusDate.isValid())route="status";
        else if(!g.site.spaceChanges.isEmpty() || !g.site.spaceRequirements.isEmpty() ||
                !g.site.stock.isEmpty() || !g.site.materials.isEmpty())route="site";
        QMap<int,int> degree;
        QVector<int> order;
        for(int id:g.leafOrder){
            cal.poll();
            const auto &a=g.byId[id];
            if(a.execution!=ActivityExecution{} || a.eventStatus!=EventStatus::Derived)route="facts_or_event";
            else if(a.production.mode!=DurationMode::Fixed || a.noisy)route="duration_or_noise";
            if(a.type!=ActivityType::Milestone && usesWorkCalendar(a,cal))continuous=false;
            const double minutes=forecastMinutes(a).value_or(0);
            ranks[ReadyRule::Shortest][id]=minutes;
            ranks[ReadyRule::Longest][id]=-minutes;
            ranks[ReadyRule::Successors][id]=-double(g.outgoing.value(id).size());
            ranks[ReadyRule::Scarcity][id]=-scarcity(a,g.resources);
            if(!(degree[id]=int(g.incoming.value(id).size())))order.append(id);
        }
        for(const auto &d:m.dependencies){
            if(d.lagDays<0)route="negative_lag";
            if(d.calendar!=LagCalendar::CalendarDay)continuous=false;
        }
        for(qsizetype i=0;i<order.size();++i){
            cal.poll();
            for(int next:g.outgoing.value(order[i]))if(!--degree[next])order.append(next);
        }
        // Negative keys put longer tails first. Working lags are deliberately
        // omitted from heuristic lengths, never from the decoder.
        QMap<int,qint64> tail;
        for(auto it=order.crbegin();it!=order.crend();++it){
            cal.poll();
            int id=*it;
            tail[id]+=qint64(ranks[ReadyRule::Shortest][id])*60000;
            ranks[ReadyRule::Tail][id]=-double(tail[id]);
            for(const auto &d:g.incoming.value(id)){
                auto &t=tail[d.predecessor];
                const qint64 lag=d.calendar==LagCalendar::CalendarDay?qRound64(d.lagDays*86400000):0;
                // Suppress the bound if an extreme chain cannot fit in milliseconds.
                if(tail[id]>std::numeric_limits<qint64>::max()-lag-qint64(INT_MAX)*60000){
                    continuous=false;
                    continue;
                }
                t=std::max(t,tail[id]+lag);
            }
        }
        if(!route.isEmpty())return;
        bool constrained=!g.resources.isEmpty();
        for(const auto &a:m.tasks){
            constrained|=a.needsSharedCrew() || a.assignedCrew.has_value() || !a.resources.isEmpty();
            if(a.previousDates || a.previousCrewId || a.previousProductiveIntervals)route="baseline";
        }
        if(constrained)route="resource";
        if(o.optimizationGoal!=OptimizationGoal::Earliest)route="objective";
        if(route.isEmpty())route="single_pass";
        if(!continuous || order.isEmpty())return;
        // FS relaxation on elapsed time. Root earliestStart replaces the
        // default project origin, matching SerialPass.
        const auto origin=cal.nextWorkTime(m.projectStart);
        QMap<int,QDateTime> starts,finish;
        for(int id:order){
            cal.poll();
            const auto &a=g.byId[id];
            auto start=a.earliestStart;
            if(!start.isValid() && !g.incoming.contains(id))start=origin;
            for(const auto &d:g.incoming.value(id))
                start=std::max(start,finish[d.predecessor].addMSecs(qRound64(d.lagDays*86400000)));
            starts[id]=start;
            finish[id]=start.addSecs(qint64(a.durationMinutes)*60);
            bound=std::max(bound,finish[id]);
        }
        for(int id:order){
            const auto value=starts[id].msecsTo(bound)-tail[id];
            ranks[ReadyRule::Slack][id]=double(value);
            if(!constrained)slack[id]=value;
        }
    }
};
}
