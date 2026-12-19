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
    if(!decisions)for(const auto &comment:input.comments)w.text+=comment+'\n';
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
    const auto &catalog=input.catalog;
    auto label=[](const auto &v){return QString::number(v.id)+" name="+quote(v.name)+" notes="+quote(v.notes);};
    auto order=[](int i){return " sort_order="+QString::number(i);};
    for(const auto &t:catalog.trades)w.line("TRADES","name="+quote(t.name)+" color="+quote(t.color)+order(t.sortOrder));
    for(const auto &p:catalog.processes){
        QString row=label(p)+" trade="+quote(p.defaultTrade);
        if(catalog.standards.contains(p.id)){
            const auto standard=catalog.standards[p.id];
            row+=" productivity="+n(standard.unitsPerCrewHour)+" unit="+quote(standard.unit)+" efficiency="+n(standard.efficiency);
        }
        w.line("PROCESSES",row);
    }
    for(const auto &s:catalog.steps)w.line("WORK_STEPS",label(s)+" process="+QString::number(s.templateId)
        +" trade="+quote(s.defaultTrade)+" type="+token(s.type)+" role="+token(s.role)
        +" duration_minutes="+QString::number(s.durationMinutes)+" calendar="+token(s.calendar)
        +" noisy="+b(s.noisy)+" status="+token(s.eventStatus)+order(s.sortOrder));
    for(bool work:{false,true})for(const auto &d:work?catalog.stepLinks:catalog.processLinks)
        w.line(work?"STEP_LINKS":"PROCESS_LINKS",QString::number(d.id)+" from="+QString::number(d.predecessor)
            +" to="+QString::number(d.successor)+" lag_days="+n(d.lagDays)+" calendar="+token(d.calendar)+" category="+d.category);
    for(const auto &v:catalog.nodes)w.line("PATH_NODES",label(v)+" type="+token(v.type));
    for(const auto &e:catalog.segments)w.line("PATH_SEGMENTS",label(e)+" from="+QString::number(e.fromNodeId)
        +" to="+QString::number(e.toNodeId)+" direction="+token(e.direction)+" resource=R"+QString::number(e.resourceId)
        +" travel_minutes="+QString::number(e.travelMinutes));
    for(const auto &v:catalog.routes)w.line("ROUTES",label(v)+" trade="+quote(v.defaultTrade)+opt("alternative",v.alternativeRouteId,""));
    for(const auto &v:catalog.routeSteps)w.line("ROUTE_STEPS",QString::number(v.id)+" route="+QString::number(v.routeId)
        +" segment="+QString::number(v.segmentId)+" duration_minutes="+QString::number(v.durationMinutes)
        +" demand="+n(v.demand)+" reverse="+b(v.reverse)+order(v.sortOrder));
    QStringList sessions;
    for(auto [from,to]:c.sessions){
        if(from.second() || from.msec() || to.second() || to.msec())throw std::invalid_argument("工作时段仅支持整分钟");
        sessions<<from.toString("HH:mm")+"-"+to.toString("HH:mm");
    }
    w.line("CALENDAR","workdays="+(c.weekendWorking?allDays:weekdays)+" sessions="+sessions.join(',')+" ignore_noise="+b(c.ignoreNoiseRestrictions));
    for(auto [d,v]:c.exceptions.asKeyValueRange())w.line("CALENDAR_EXCEPTIONS",day(d)+" working="+b(v)
        +(catalog.holidays.contains(d)?" name="+quote(catalog.holidays[d]):QString()));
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
        w.line("RESOURCE_AVAILABILITY",resourceId(v)+" "+day(d)+" available="+b(x)
            +(catalog.exceptions.contains({v.id,d})?" name="+quote(catalog.exceptions[{v.id,d}]):QString()));
    for(const auto &v:pool)for(auto [d,x]:v.dailyCapacity.asKeyValueRange())
        w.line("RESOURCE_CAPACITY",resourceId(v)+" "+day(d)+" capacity="+QString::number(x));
    for(bool event:{false,true})for(const auto &a:tasks){
        if(event!=(a.type==ActivityType::Milestone))continue;
        QString row=activityId(a)+" name="+quote(a.name)+opt("parent",a.parentId,"T")+at("earliest",a.earliestStart)
            +" priority="+QString::number(a.priority)+" sort_order="+QString::number(a.sortOrder)
            +" manual_order="+b(a.manualOrder)+" notes="+quote(a.notes);
        if(!catalog.processes.empty())row+=opt("process",a.processTemplateId,"")+opt("step",a.workTemplateStepId,"")+opt("instance",a.templateInstanceId,"T");
        if(!catalog.routes.empty())row+=opt("route",a.routeTemplateId,"");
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
        if(usesProduction(p.mode))
            row+=" quantity="+n(p.quantity)+" unit="+quote(p.unit)+" productivity="+n(p.unitsPerCrewHour)+" efficiency="+n(p.efficiency);
        w.line("TASKS",row);
    }
    auto links=m.dependencies;
    std::sort(links.begin(),links.end(),[](auto &a,auto &b){
        return std::tie(a.predecessor,a.successor)<std::tie(b.predecessor,b.successor);
    });
    for(auto &d:links)if(!(d.templateRelationId && catalog.processLinks.contains(*d.templateRelationId)) &&
                           !(d.workTemplateStepRelationId && catalog.stepLinks.contains(*d.workTemplateStepRelationId)))
        w.line("DEPENDENCIES",aid(d.predecessor)+" -> "+aid(d.successor)+" lag_days="+n(d.lagDays)
        +" calendar="+token(d.calendar)+" category="+d.category+" source="+d.sourceType);
    for(auto &a:tasks){
        for(auto [id,v]:a.methods.asKeyValueRange()){
            auto key="XM"+QString::number(id);
            auto line=key+" task="+activityId(a)+" name="+quote(v.name);
            if(v.duration)line+=" duration="+QString::number(*v.duration)+"min";
            if(v.productivity)line+=" productivity="+n(*v.productivity);
            if(v.efficiency)line+=" efficiency="+n(*v.efficiency);
            if(!v.trade.isEmpty())line+=" trade="+quote(v.trade);
            w.line("EXECUTION_MODES",line);
            for(const auto &q:v.requirements)
                w.line("MODE_REQUIREMENTS",key+" "+rid(q.resourceId)+" demand="+n(q.demand)+" occupancy="+value(occupations,int(q.occupancy)));
        }
        if(a.selection.policy!=ModePolicy::Auto)
            w.line("MODE_SELECTION",activityId(a)+" policy="+(a.selection.policy==ModePolicy::Locked?"locked":"prefer")+" method=XM"+QString::number(a.selection.method));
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
        if(a.actualMethod)row+=" actual_method=XM"+QString::number(a.actualMethod);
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
        if(!a.previousMethod && !a.previousDates && !a.previousCrewId && !a.previousProductiveIntervals)continue;
        QString row=activityId(a)+(a.previousDates?span(*a.previousDates):"")+opt("crew",a.previousCrewId,"C");
        if(a.previousMethod)row+=" method=XM"+QString::number(a.previousMethod);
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
