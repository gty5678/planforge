#include "planforge/site_conditions.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace pf {
namespace {
[[noreturn]] void invalid(int id,QString field){
    throw std::invalid_argument(QString("资源 %1 定义或需求无效：%2").arg(id).arg(field).toStdString());
}
void checkDefinition(const Resource &r,const QSet<int> &events){
    token(r.type);
    if(r.id<=0 || !std::isfinite(r.capacity) || r.capacity<0)invalid(r.id,"id/capacity");
    if(!std::isfinite(r.demand) || r.demand<=0)invalid(r.id,"demand");
    if(r.availableUntil.isValid() && r.availableUntil<r.availableFrom)invalid(r.id,"available_until");
    for(auto event:{r.activationEventId,r.deactivationEventId})if(event && !events.contains(*event))invalid(r.id,"activation/deactivation");
    for(auto [d,c]:r.dailyCapacity.asKeyValueRange())if(!d.isValid() || c<=0)invalid(r.id,"daily_capacity");
    for(auto d:r.availabilityExceptions.keys())if(!d.isValid())invalid(r.id,"availability");
}
void checkCopy(const ResourceDefinition &a,const ResourceDefinition &b){
    if(a.type!=b.type)invalid(a.id,"type");
    if(a.name!=b.name)invalid(a.id,"name");
    if(a.capacity!=b.capacity)invalid(a.id,"capacity");
    if(a.enabled!=b.enabled)invalid(a.id,"enabled");
    if(a.skills!=b.skills)invalid(a.id,"skills");
    if(a.availabilityExceptions!=b.availabilityExceptions)invalid(a.id,"availabilityExceptions");
    if(a.dailyCapacity!=b.dailyCapacity)invalid(a.id,"dailyCapacity");
    if(a.isWorkface!=b.isWorkface)invalid(a.id,"isWorkface");
    if(a.activationEventId!=b.activationEventId)invalid(a.id,"activationEventId");
    if(a.deactivationEventId!=b.deactivationEventId)invalid(a.id,"deactivationEventId");
    if(a.pathSegmentId!=b.pathSegmentId)invalid(a.id,"pathSegmentId");
    if(a.availableFrom!=b.availableFrom)invalid(a.id,"availableFrom");
    if(a.availableUntil!=b.availableUntil)invalid(a.id,"availableUntil");
}
}
Activity effectiveActivity(const Activity &task,int method,const QMap<int,Resource> &pool){
    if(!task.methods.contains(method))throw std::invalid_argument("施工方式不属于任务");
    const auto &v=task.methods[method];
    Activity a=task;
    if(v.duration)a.durationMinutes=*v.duration;
    if(v.productivity)a.production.unitsPerCrewHour=*v.productivity;
    if(v.efficiency)a.production.efficiency=*v.efficiency;
    if(!v.trade.isEmpty())a.trade=v.trade;
    QSet<int> used;
    for(const auto &r:task.resources)used.insert(r.id);
    for(const auto &q:task.requirements)used.insert(q.resourceId);
    for(const auto &q:v.requirements){
        auto r=pool.value(q.resourceId);
        if(r.type!=ResourceType::Equipment || used.contains(r.id) || !std::isfinite(q.demand) || q.demand<=0 ||
           q.phaseMinutes || q.releaseEventId || (q.occupancy!=OccupancyMode::FullActivitySpan && q.occupancy!=OccupancyMode::ProductiveTime))
            invalid(q.resourceId,"施工方式设备缺失、重复或占用无效");
        used.insert(r.id);
        r.demand=q.demand;r.occupancy=q.occupancy;r.phaseMinutes=0;r.releaseEventId.reset();
        a.resources.append(r);
    }
    a.methods.clear();a.selection={};a.actualMethod=0;a.previousMethod=0;
    forecastMinutes(a);
    return a;
}

ScheduleModel SchedulingEngine::normalize(ScheduleModel m,const ScheduleOptions &o){
    token(o.optimizationGoal);token(o.resourceLevelingMode);
    m.calendar.validate();
    if(!m.projectStart.isValid() || m.calendar.dailyMinutes()<=0)throw std::invalid_argument("项目开始或工作日历无效");
    for(auto day:m.calendar.exceptions.keys())if(!day.isValid())throw std::invalid_argument("无效日历日期");
    if(o.maxCandidates<1 || o.maxIterations<1 || o.repairDepth<0 || o.repairDepth>128 || o.horizonDays<1 || o.timeoutMs<0 ||
        o.crewMaxConsecutiveDays<0 || (o.crewMaxDailyHours && (!std::isfinite(*o.crewMaxDailyHours) || *o.crewMaxDailyHours<=0 || *o.crewMaxDailyHours>24)))
        throw std::invalid_argument("搜索预算或班组工时无效");
    const auto boundary=civil(o.statusDate,m.calendar.sessions.first().first);
    QMap<int,std::optional<int>> parents;
    QSet<int> summaries,events;
    QMap<int,QDateTime> instanceStarts;
    for(const auto &a:std::as_const(m.tasks)){
        m.calendar.poll();
        if(a.id<=0 || parents.contains(a.id))throw std::invalid_argument("任务编号无效或重复");
        parents[a.id]=a.parentId;
        if((a.templateInstanceId==a.id || a.routeTemplateId) && a.earliestStart.isValid())
            instanceStarts.insert(a.id,a.earliestStart);
        if(a.parentId)summaries.insert(*a.parentId);
        if(a.type==ActivityType::Milestone)events.insert(a.id);
    }
    events.subtract(summaries);
    QMap<int,Resource> pool;
    if(m.availableResources)for(auto r:*m.availableResources){
        checkDefinition(r,events);
        if(pool.contains(r.id))invalid(r.id,"重复 ID");
        r.activationAt={};r.releaseAt={};
        pool.insert(r.id,r);
    }
    QMap<int,int> degrees;
    for(auto &a:m.tasks){
        token(a.type);token(a.calendar);token(a.eventStatus);token(a.spatialOccupancy);
        const bool event=a.type==ActivityType::Milestone,summary=summaries.contains(a.id);
        if(!summary)degrees[a.id]=0;
        QSet<int> seen{a.id};
        for(auto p=a.parentId;p;p=parents.value(*p)){
            if(!parents.contains(*p) || seen.contains(*p) || seen.size()>128)throw std::invalid_argument("父级引用无效、循环或层级超过 128");
            seen.insert(*p);
            if(!summary && instanceStarts.contains(*p))
                a.earliestStart=std::max(a.earliestStart,instanceStarts.value(*p));
        }
        if(a.durationMinutes<0 || (event && a.durationMinutes) || (!summary && !event && !a.durationMinutes))
            throw std::invalid_argument("任务工期无效");
        if((event || summary) && (a.execution.status!=ExecutionStatus::Unknown || a.production.mode!=DurationMode::Fixed))
            throw std::invalid_argument("汇总和事件不能设置施工实绩或生产率");
        if((!event && a.eventStatus!=EventStatus::Derived) ||
           (event && a.eventTime.isValid()!=(a.eventStatus==EventStatus::Planned || a.eventStatus==EventStatus::Occurred)))
            throw std::invalid_argument("事件状态或时间无效");
        if(!std::isfinite(a.trafficReduction) || a.trafficReduction<0 ||
           (a.crewOccupancy!=OccupancyMode::ProductiveTime && a.crewOccupancy!=OccupancyMode::FullActivitySpan))
            throw std::invalid_argument("交通折减或班组占用模式无效");
        a.execution.validate(boundary);forecastMinutes(a);
        if(a.production.mode==DurationMode::QuantityDriven && !a.needsSharedCrew())throw std::invalid_argument("工程量模式要求共享班组");
        if(a.previousProductiveIntervals){
            QDateTime end;
            for(auto part:*a.previousProductiveIntervals){
                if(!part.start.isValid() || part.start<end || part.finish<=part.start ||
                   (a.previousDates && (part.start<a.previousDates->start || part.finish>a.previousDates->finish)))
                    throw std::invalid_argument("历史计划工作区间无效");
                end=part.finish;
            }
        }
        if(a.previousDates && (!a.previousDates->start.isValid() || a.previousDates->finish<a.previousDates->start))
            throw std::invalid_argument("历史计划时间无效");
        for(const auto &r:std::as_const(a.resources)){
            checkDefinition(r,events);
            if(pool.contains(r.id))checkCopy(r,pool[r.id]);
            else if(m.availableResources)invalid(r.id,"显式资源池缺失");
            else pool.insert(r.id,r);
            a.requirements.append(r.requirement());
        }
        a.resources.clear();
    }
    if(!m.availableResources && std::any_of(m.tasks.cbegin(),m.tasks.cend(),[](const auto &a){return !a.methods.isEmpty();}))
        m.availableResources=pool.values();
    QSet<int> methodIds;
    for(auto &a:m.tasks){
        const auto policy=a.selection.policy;
        if((a.previousMethod && !a.methods.contains(a.previousMethod)) ||
           policy<ModePolicy::Auto || policy>ModePolicy::Locked ||
           (policy==ModePolicy::Auto?a.selection.method!=0:!a.methods.contains(a.selection.method)) ||
           (a.actualMethod && (!a.methods.contains(a.actualMethod) || !a.execution.actualStart.isValid() ||
             (policy==ModePolicy::Locked && a.actualMethod!=a.selection.method))))
            throw std::invalid_argument("施工方式选择或实绩引用无效");
        if(!a.methods.isEmpty()){
            const bool fixed=a.production.mode==DurationMode::Fixed;
            if(a.methods.size()<2 || summaries.contains(a.id) ||
               (a.type!=ActivityType::Construction && a.type!=ActivityType::Logistics) ||
               (!fixed && a.production.mode!=DurationMode::QuantityDriven))
                throw std::invalid_argument("施工方式至少两项且仅适用于固定或工程量末级施工、物流任务");
            if(a.execution.actualStart.isValid() && !a.actualMethod)throw std::invalid_argument("实绩缺少 actual_method");
            QSet<QString> names;
            for(auto [id,v]:std::as_const(a.methods).asKeyValueRange()){
                if(id<=0 || methodIds.contains(id) || names.contains(v.name.trimmed()) || v.name.trimmed().isEmpty() ||
                   (fixed && (v.productivity || v.efficiency)) || (v.duration && (!fixed || *v.duration<=0)) ||
                   (!v.trade.isEmpty() && (!a.needsSharedCrew() || v.trade.trimmed().isEmpty())))
                    throw std::invalid_argument("施工方式编号、名称或覆盖字段无效");
                names.insert(v.name.trimmed());methodIds.insert(id);
                effectiveActivity(a,id,pool);
            }
        }
        QSet<int> used;
        for(const auto &q:std::as_const(a.requirements)){
            const int id=q.resourceId;
            if(!pool.contains(id) || used.contains(id))invalid(id,"需求引用缺失或重复");
            used.insert(id);
            if(!std::isfinite(q.demand) || q.demand<=0 || pool[id].type==ResourceType::Crew)invalid(id,"demand/crew");
            if(q.occupancy<OccupancyMode::FullActivitySpan || q.occupancy>OccupancyMode::UntilReleaseEvent ||
                ((q.occupancy==OccupancyMode::StartPhase || q.occupancy==OccupancyMode::FinishPhase) && q.phaseMinutes<=0))
                invalid(id,"occupancy/phase_minutes");
            if(q.occupancy==OccupancyMode::UntilReleaseEvent && (!q.releaseEventId || !events.contains(*q.releaseEventId) || *q.releaseEventId==a.id))
                invalid(id,"release_event");
            auto r=pool.value(id);r.demand=q.demand;r.occupancy=q.occupancy;r.phaseMinutes=q.phaseMinutes;
            r.releaseEventId=q.releaseEventId;r.activationAt={};r.releaseAt={};
            a.resources.append(r);
        }
        a.requirements.clear();
        const auto &x=a.execution;
        if(x.actualCrewId && pool.value(*x.actualCrewId).type!=ResourceType::Crew)invalid(*x.actualCrewId,"actual_crew");
        for(int id:x.actualOccupancy.keys())if(!pool.contains(id))invalid(id,"actual_occupancy");
    }
    QMap<int,QVector<int>> edges;
    QSet<QPair<int,int>> pairs;
    for(const auto &d:std::as_const(m.dependencies)){
        token(d.calendar);
        auto pair=qMakePair(d.predecessor,d.successor);
        if(pairs.contains(pair))throw std::invalid_argument("重复 FS 关系");
        pairs.insert(pair);
        if(!degrees.contains(d.predecessor) || !degrees.contains(d.successor) ||
           !std::isfinite(d.lagDays) || d.lagDays<0 || d.lagDays>3650000)throw std::invalid_argument("FS 末级任务引用或间隔无效");
        edges[d.predecessor].append(d.successor);++degrees[d.successor];
    }
    auto ready=degrees.keys(0);
    for(qsizetype i=0;i<ready.size();++i){
        m.calendar.poll();
        for(int next:edges.value(ready[i]))if(--degrees[next]==0)ready.append(next);
    }
    if(ready.size()!=degrees.size())throw std::invalid_argument("FS 工序关系中存在循环");
    validateSite(m,o);
    return m;
}
}
