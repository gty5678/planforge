#include "engine_profile.h"
#include "engine_internal.h"
#include "planforge/resource_allocation.h"
#include <algorithm>

namespace pf::engine {
namespace {
void timeline(const Compiled &g,ScheduleResult &r){
    QMap<int,QString> units;
    for(const auto &m:g.site.materials){
        units[m.id]=m.unit;
        r.timeline.append({"opening","fact",m.id,0,m.openingAt,m.openingStock,m.unit});
    }
    const QStringList kinds{"pending","expected","received","consumed","demand"};
    for(const auto &e:g.site.stock){
        g.model.calendar.poll();
        const bool fact=e.kind==StockKind::Received || e.kind==StockKind::Consumed;
        auto time=e.kind==StockKind::Expected && e.taskId?r.dates.value(e.taskId).finish:e.time;
        r.timeline.append({kinds[int(e.kind)],fact?"fact":time.isValid()?"forecast":"unknown",
                           e.materialId,e.taskId,time,e.quantity,e.unit});
    }
    for(auto [task,list]:std::as_const(r.reservations).asKeyValueRange())
        for(auto [id,q]:list.asKeyValueRange())
            r.timeline.append({"reserved","forecast",id,task,r.dates.value(task).start,q,units[id]});
    for(const auto &s:g.site.spaceChanges){
        auto time=s.taskId?r.dates.value(s.taskId).finish:s.confirmedAt;
        r.timeline.append({"space",!s.taskId?"fact":time.isValid()?"forecast":"unknown",
                           s.spaceId,s.taskId,time,{}, {},s.flag,s.value});
    }
    std::stable_sort(r.timeline.begin(),r.timeline.end(),[](const auto &a,const auto &b){
        return std::tie(a.time,a.entityId,a.taskId,a.kind)<std::tie(b.time,b.entityId,b.taskId,b.kind);
    });
}

void usage(const Compiled &g,ScheduleResult &r){
    // Integrate forecast demand and nominal capacity on identical wall-clock
    // intervals. Daily overrides split the sweep even when no load changes.
    QMap<int,QMap<QDateTime,double>> loads;
    for(auto [id,resources]:std::as_const(r.occupancy).asKeyValueRange()){
        g.model.calendar.poll();
        QMap<int,double> demands;
        for(const auto &res:taskResources(g.byId[id]))demands[res.id]=res.demand;
        if(r.crewAssignments.contains(id)){
            int crew=r.crewAssignments[id];
            demands[crew]=g.resources[crew].demand;
        }
        if(r.actuals.value(id).status==ExecutionStatus::Completed)
            demands.insert(r.actuals.value(id).actualDemand);
        for(auto [rid,parts]:resources.asKeyValueRange())for(auto part:parts){
            loads[rid][part.start]+=demands.value(rid);
            loads[rid][part.finish]-=demands.value(rid);
        }
    }
    for(auto [id,resource]:g.resources.asKeyValueRange()){
        auto &stats=r.usage[id];
        auto &events=loads[id];
        if(events.isEmpty())continue;
        stats.window={events.firstKey(),events.lastKey()};
        for(auto day:resource.dailyCapacity.keys())for(auto date:{day,day.addDays(1)}){
            auto at=civil(date,QTime(0,0));
            if(at>stats.window.start && at<stats.window.finish)events[at]+=0;
        }
        double active=0;
        for(auto it=events.cbegin();std::next(it)!=events.cend();++it){
            g.model.calendar.poll();
            active+=it.value();
            stats.peak=std::max(stats.peak,active);
            double hours=it.key().msecsTo(std::next(it).key())/3600000.;
            auto day=it.key().date();
            double cap=resource.dailyCapacity.contains(day)?resource.dailyCapacity[day]:resource.capacity;
            stats.loadHours+=active*hours;
            stats.capacityHours+=cap*hours;
        }
        if(stats.capacityHours>0)stats.utilization=stats.loadHours/stats.capacityHours;
    }
}
void pending(const Compiled &g,const ScheduleOptions &options,ScheduleResult &r){
    for(int id:g.leafOrder){
        if(!r.pendingTaskIds.contains(id))continue;
        QSet<int> seen;
        QVector<int> stack{id},roots;
        while(!stack.isEmpty()){
            if(options.cancelRequested && options.cancelRequested->load())return;
            int next=stack.takeLast();
            if(seen.contains(next))continue;
            seen.insert(next);
            bool root=true;
            for(const auto &c:r.conflicts.value(next))for(int other:c.blockers)
                if(r.pendingTaskIds.contains(other)){stack.append(other);root=false;}
            if(root)roots.append(next);
            if(next!=id)r.downstream[next].append(id);
        }
        std::sort(roots.begin(),roots.end());
        r.pendingRoots[id]=roots;
    }
}
}
void analyze(const Compiled &g,const ScheduleOptions &options,ScheduleResult &r){
    Phase phase(&Profile::analyze);
    timeline(g,r);
    usage(g,r);
    pending(g,options,r);
    auto calendar=g.model.calendar;
    // A verified plan remains reportable after exhausting the search budget.
    for(auto [id,span]:std::as_const(r.forecast).asKeyValueRange()){
        if(options.cancelRequested && options.cancelRequested->load())return;
        const auto &task=g.byId[id];
        if(task.type==ActivityType::Milestone)r.remainingMinutes[id]=0;
        auto &causes=r.causes[id];
        auto bound=[&](QString code,QDateTime time,int pred=0){
            if(!time.isValid())return;
            ScheduleConflict cause{code,0,{},{}};
            cause.releaseAt=cause.readyAt=time;
            if(pred)cause.blockers.append(pred);
            causes.append(cause);
        };
        if(task.earliestStart.isValid())bound("EARLIEST_START",task.earliestStart);
        else if(!g.incoming.contains(id) && task.eventStatus!=EventStatus::Planned)
            bound("PROJECT_START",usesWorkCalendar(task,calendar) && task.type!=ActivityType::Milestone?
                  calendar.nextWorkTime(g.model.projectStart):g.model.projectStart);
        if(options.statusDate.isValid())bound("DATA_DATE",civil(options.statusDate,calendar.sessions.first().first));
        bound("RESUME",task.execution.resumeAt);
        if(task.eventStatus==EventStatus::Planned)bound("PLANNED_EVENT",task.eventTime);
        for(const auto &d:g.incoming.value(id)){
            auto time=r.dates.value(d.predecessor).finish;
            if(!time.isValid())continue;
            time=d.calendar==LagCalendar::Workday?calendar.addMilliseconds(time,qRound64(d.lagDays*calendar.dailyMinutes()*60000)):
                                                  time.addMSecs(qRound64(d.lagDays*86400000));
            bound("FS",time,d.predecessor);
        }
        // Include event bounds that were already satisfied when the chosen
        // window was tried. A finish phase binds on occupancy, not task start.
        const auto occupied=r.occupancy.value(id);
        for(auto [resource,parts]:occupied.asKeyValueRange()){
            auto activation=g.resources.value(resource).activationEventId;
            if(!activation || parts.isEmpty() || !r.dates.contains(*activation))continue;
            if(std::any_of(causes.cbegin(),causes.cend(),[&](const auto &c){
                return c.resourceId==resource && c.code=="ACTIVATION";
            }))continue;
            ScheduleConflict gate{"ACTIVATION",resource,{*activation},parts.first()};
            gate.releaseAt=r.dates.value(*activation).finish;
            if(parts.first().start==gate.releaseAt)gate.readyAt=span.start;
            causes.append(gate);
        }
        bool known=false;
        for(auto &c:causes){
            if(c.readyAt.isValid() && usesWorkCalendar(task,calendar) && task.eventStatus!=EventStatus::Planned)
                c.readyAt=calendar.nextWorkTime(c.readyAt);
            c.binding=c.readyAt==span.start;
            known|=c.binding;
            if(c.binding && c.resourceId)++r.usage[c.resourceId].bindingCount;
            if(!c.blockers.isEmpty() && !c.materialId && !c.spaceId){
                bool fact=false,forecast=false;
                for(int other:c.blockers){
                    bool actual=!r.forecast.contains(other);
                    if(c.code=="CAPACITY"){
                        actual=false;
                        const auto &x=g.byId[other].execution;
                        auto history=x.actualCrewId==c.resourceId?x.actualWorkIntervals:x.actualOccupancy.value(c.resourceId);
                        for(auto p:history)if(p.start<c.window.finish && p.finish>c.window.start)actual=true;
                        for(const auto &res:g.byId[other].resources)
                            if(res.id==c.resourceId && res.occupancy==OccupancyMode::UntilReleaseEvent &&
                               r.dates.value(*res.releaseEventId).finish==c.releaseAt)c.eventId=*res.releaseEventId;
                    }
                    fact|=actual;forecast|=!actual;
                }
                c.source=fact?(forecast?"mixed":"fact"):"forecast";
            }
        }
        if(!known){
            ScheduleConflict unknown{"DRIVER_UNKNOWN",0,{},span};
            unknown.source="unknown";
            causes.append(unknown);
        }
    }
}
}
