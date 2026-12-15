#include "common.h"
#include <stdexcept>
#include <algorithm>
#include <tuple>

namespace pf::text {
QString quote(QString s){
    if(s.contains('\r') || s.contains(QChar::Null))throw std::invalid_argument("文本含不可表示的回车或 NUL");
    return '"'+s.replace("\\","\\\\").replace("\"","\\\"").replace("\n","\\n").replace("\t","\\t")+'"';
}
namespace {
QString n(double x){return QString::number(x,'g',17);}
QString b(bool x){return x?"true":"false";}
QString day(QDate d){return d.toString(Qt::ISODate);}
QString opt(QString key,std::optional<int> id,QString prefix){
    return id?" "+key+"="+prefix+QString::number(*id):QString();
}
QString at(QString key,QDateTime t){return t.isValid()?" "+key+"="+timestamp(t):QString();}
QString span(Span p){return at("start",p.start)+at("finish",p.finish);}
QString value(const QStringList &list,int i){
    if(i<0 || i>=list.size())throw std::invalid_argument("未知快照枚举");
    return list[i];
}
struct Writer {
    QString last,text;
    int records=0;
    void line(QString section,QString record){
        if(record.size()>65536 || ++records>100000)throw std::invalid_argument("规范输出超过行或记录数限制");
        if(last!=section){
            if(!last.isEmpty())text+='\n';
            text+="["+section+"]\n";last=section;
        }
        text+=record+'\n';
    }
};
}
static QByteArray render(const Input &input,bool decisions){
    Writer w;
    const auto m=SchedulingEngine::normalize(input.model,input.options);const auto &o=input.options;const auto &c=m.calendar;
    w.line("FORMAT","version=1");
    auto setting=[&](QString key,QString v){w.line("PROJECT",key+"="+v);};
    setting("name",quote(input.name));setting("start",timestamp(m.projectStart));
    if(o.requiredFinish.isValid())setting("required_finish",day(o.requiredFinish));
    if(o.statusDate.isValid())setting("data_date",day(o.statusDate));
    setting("objective",token(o.optimizationGoal));setting("resource_leveling",token(o.resourceLevelingMode));
    setting("crew_max_daily_hours",o.crewMaxDailyHours?n(*o.crewMaxDailyHours):"none");
    setting("crew_max_consecutive_days",QString::number(o.crewMaxConsecutiveDays));
    setting("pool",m.availableResources?"explicit":"inferred");
    if(!decisions && !input.sourceDb.isEmpty())setting("source_db",quote(input.sourceDb));
    if(!decisions && input.sourceRun)setting("source_run",QString::number(input.sourceRun));
    QStringList sessions;
    for(auto [from,to]:c.sessions){
        if(from.second() || from.msec() || to.second() || to.msec())throw std::invalid_argument("工作时段仅支持整分钟");
        sessions<<from.toString("HH:mm")+"-"+to.toString("HH:mm");
    }
    w.line("CALENDAR","workdays="+(c.weekendWorking?allDays:weekdays)+" sessions="+sessions.join(',')+" ignore_noise="+b(c.ignoreNoiseRestrictions));
    for(auto [d,v]:c.exceptions.asKeyValueRange())w.line("CALENDAR_EXCEPTIONS",day(d)+" working="+b(v));
    QMap<int,Resource> pool;
    QMap<int,Activity> tasks;
    QSet<int> parents;
    for(auto &a:m.tasks){
        tasks.insert(a.id,a);if(a.parentId)parents.insert(*a.parentId);
        if(!m.availableResources)for(auto &r:a.resources)pool.insert(r.id,r);
    }
    if(m.availableResources)for(auto &r:*m.availableResources)pool.insert(r.id,r);
    auto rid=[&](int id){return resourceId(pool.value(id));};
    auto aid=[&](int id){return activityId(tasks.value(id));};
    for(auto &v:pool){
        auto skills=v.skills;skills.sort();
        for(auto &skill:skills)if(skill.contains(',') || skill=="[]")throw std::invalid_argument("工种列表无法表示");
        QString row=resourceId(v)+" name="+quote(v.name)+" type="+token(v.type)+" capacity="+n(v.capacity)
            +" enabled="+b(v.enabled)+" skills="+(skills.isEmpty()?"[]":quote(skills.join(',')))
            +" is_workface="+b(v.isWorkface)+" notes="+quote(v.notes)
            +opt("activation",v.activationEventId,"EV")+opt("deactivation",v.deactivationEventId,"EV");
        if(v.type==ResourceType::Crew)row+=" crew_demand="+n(v.demand);
        if(v.availableFrom.isValid())row+=" available_from="+day(v.availableFrom);
        if(v.availableUntil.isValid())row+=" available_until="+day(v.availableUntil);
        w.line("RESOURCES",row);
    }
    for(const auto &v:pool)for(auto [d,x]:v.availabilityExceptions.asKeyValueRange())
        w.line("RESOURCE_AVAILABILITY",resourceId(v)+" "+day(d)+" available="+b(x));
    for(const auto &v:pool)for(auto [d,x]:v.dailyCapacity.asKeyValueRange())
        w.line("RESOURCE_CAPACITY",resourceId(v)+" "+day(d)+" capacity="+QString::number(x));
    for(bool event:{false,true})for(const auto &a:tasks){
        if(event!=(a.type==ActivityType::Milestone))continue;
        QString row=activityId(a)+" name="+quote(a.name)+opt("parent",a.parentId,"T")+at("earliest",a.earliestStart)
            +" priority="+QString::number(a.priority)+" sort_order="+QString::number(a.sortOrder)
            +" manual_order="+b(a.manualOrder)+" notes="+quote(a.notes);
        if(event){
            row+=" calendar="+token(a.calendar)+" trade="+quote(a.trade);
            if(!decisions || a.eventStatus!=EventStatus::Occurred)row+=" status="+token(a.eventStatus)+at("time",a.eventTime);
            w.line("EVENTS",row);continue;
        }
        auto &p=a.production;
        row+=" type="+token(a.type)+" duration="+QString::number(a.durationMinutes)+"min mode="+value(modes,int(p.mode))
            +" calendar="+token(a.calendar)+" noisy="+b(a.noisy)+" trade="+quote(a.trade)
            +" crew_required="+b(a.crewRequired)+" independent_crew="+b(a.independentCrew)
            +" crew_occupancy="+value(occupations,int(a.crewOccupancy))+" spatial="+token(a.spatialOccupancy)
            +" traffic_reduction="+n(a.trafficReduction);
        if(p.mode==DurationMode::QuantityDriven)
            row+=" quantity="+n(p.quantity)+" unit="+quote(p.unit)+" productivity="+n(p.unitsPerCrewHour)+" efficiency="+n(p.efficiency);
        w.line("TASKS",row);
    }
    auto links=m.dependencies;
    std::sort(links.begin(),links.end(),[](auto &a,auto &b){
        return std::tie(a.predecessor,a.successor)<std::tie(b.predecessor,b.successor);
    });
    for(auto &d:links)w.line("DEPENDENCIES",aid(d.predecessor)+" -> "+aid(d.successor)+" lag_days="+n(d.lagDays)
        +" calendar="+token(d.calendar)+" category="+d.category+" source="+d.sourceType);
    for(auto &a:tasks){
        auto resources=a.resources;
        std::sort(resources.begin(),resources.end(),[](auto &x,auto &y){return x.id<y.id;});
        for(auto &v:resources){
            QString row=activityId(a)+" "+resourceId(v)+" demand="+n(v.demand)+" occupancy="+value(occupations,int(v.occupancy));
            if(v.phaseMinutes)row+=" phase_minutes="+QString::number(v.phaseMinutes);
            w.line("REQUIREMENTS",row+opt("release",v.releaseEventId,"EV"));
        }
    }
    for(auto &a:tasks){
        if(a.type==ActivityType::Milestone || parents.contains(a.id))continue;
        auto &x=a.execution;
        if(decisions){
            auto estimate=at("resume",x.resumeAt)+opt("remaining_minutes",x.remainingDurationMinutes,"");
            if(!estimate.isEmpty())w.line("ACTUALS",activityId(a)+estimate);
            continue;
        }
        QString row=activityId(a)+" status="+value(executions,int(x.status))+at("start",x.actualStart)+at("finish",x.actualFinish)
            +at("resume",x.resumeAt)+opt("crew",x.actualCrewId,"C")+opt("remaining_minutes",x.remainingDurationMinutes,"");
        if(x.completedQuantity)row+=" completed="+n(*x.completedQuantity);
        w.line("ACTUALS",row);
    }
    if(!decisions)for(auto &a:tasks)for(auto part:a.execution.actualWorkIntervals)w.line("ACTUAL_WORK",activityId(a)+span(part));
    if(!decisions)for(const auto &a:tasks)for(auto [id,parts]:a.execution.actualOccupancy.asKeyValueRange())
        for(auto part:parts)w.line("ACTUAL_OCCUPANCY",activityId(a)+" "+rid(id)+span(part)
            +(a.execution.actualDemand.value(id,1)==1?QString():" demand="+n(a.execution.actualDemand[id])));
    for(bool condition:{false,true})for(auto &rule:condition?m.site.spaceRequirements:m.site.spaceChanges){
        if(decisions && !rule.taskId)continue;
        QString row=(rule.taskId?aid(rule.taskId)+" ":"")+rid(rule.spaceId)+" "+value(flags,int(rule.flag))+"="+b(rule.value)+at("at",rule.confirmedAt);
        w.line(condition?"SPACE_CONDITIONS":rule.taskId?"SPACE_EFFECTS":"SPACE_STATE",row);
    }
    auto materials=m.site.materials;
    std::sort(materials.begin(),materials.end(),[](auto &a,auto &b){return a.id<b.id;});
    for(auto &mat:materials)w.line("MATERIALS","M"+QString::number(mat.id)+" name="+quote(mat.name)+" unit="+quote(mat.unit)
        +(decisions?"":" opening="+n(mat.openingStock)+at("opening_at",mat.openingAt)));
    for(auto &e:m.site.stock){
        if(decisions && (e.kind==StockKind::Consumed || e.kind==StockKind::Received))continue;
        QString row="M"+QString::number(e.materialId)+" quantity="+n(e.quantity)+" unit="+quote(e.unit)+at("time",e.time);
        if(e.kind==StockKind::Demand || e.kind==StockKind::Consumed)
            w.line(e.kind==StockKind::Demand?"MATERIAL_DEMANDS":"ACTUAL_CONSUMPTION",aid(e.taskId)+" "+row);
        else w.line("DELIVERIES",row+" status="+value(deliveries,int(e.kind))+(e.taskId?" source="+aid(e.taskId):""));
    }
    for(auto &a:tasks){
        if(!a.previousDates && !a.previousCrewId && !a.previousProductiveIntervals)continue;
        QString row=activityId(a)+(a.previousDates?span(*a.previousDates):"")+opt("crew",a.previousCrewId,"C");
        if(a.previousProductiveIntervals){
            QStringList parts;
            for(auto part:*a.previousProductiveIntervals)parts<<timestamp(part.start)+"/"+timestamp(part.finish);
            row+=" intervals="+(parts.isEmpty()?"[]":parts.join(','));
        }
        w.line("PREVIOUS_PLAN",row);
    }
    auto bytes=w.text.toUtf8();
    if(bytes.size()>maxBytes)throw std::invalid_argument("规范输出超过 16 MiB");
    return bytes;
}
QByteArray encode(const Input &input){return render(input,false);}
QByteArray planningRecords(const Input &input){return render(input,true);}
}
