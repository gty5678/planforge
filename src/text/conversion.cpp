#include "common.h"
#include "planforge/site_conditions.h"
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <tuple>
#include <climits>
#include <stdexcept>

namespace pf::text {
QString activityId(const Activity &t){return (t.type==ActivityType::Milestone?"EV":"T")+QString::number(t.id);}
QString resourceId(const Resource &r){return prefix(r.type)+QString::number(r.id);}
QString executionName(ExecutionStatus s){return executions.at(int(s));}

namespace {
void require(bool ok,QString message){
    if(!ok)throw std::invalid_argument(message.toStdString());
}
QDateTime parseTime(QString s){
    static const QRegularExpression re(R"(^[0-9]{4}-[0-9]{2}-[0-9]{2}T(?:[01][0-9]|2[0-3]):[0-5][0-9](?::[0-5][0-9](?:\.[0-9]{3})?)?$)");
    if(!re.match(s).hasMatch())return {};
    return QDateTime::fromString(s+"Z",Qt::ISODateWithMs);
}
struct Symbols {
    QMap<int,QString> tasks,resources,materials,methods;
};
struct Reader {
    Record row;
    const Symbols &symbols;
    Location here;
    Reader(Record record,const Symbols &s):row(std::move(record)),symbols(s),here(row.at){}
    bool has(QString key)const{return row.fields.contains(key);}
    [[noreturn]] void fail(QString message,QString code="PFL400")const{throw Diagnostic{here,code,message};}
    QString get(QString key,QString fallback={},bool label=false,bool quoted=false){
        if(!has(key)){
            here=row.at;
            if(fallback.isNull())fail("缺少字段 "+key,"PFL100");
            return fallback;
        }
        auto f=row.fields.take(key);here=f.at;
        if((!label && f.quoted) || (quoted && !f.quoted))fail(key+" 引号使用错误");
        return f.value;
    }
    QString name(){
        auto s=get("name",{},true,true);
        if(s.trimmed().isEmpty())fail("名称为空");
        return s;
    }
    void finish(){
        if(!row.fields.isEmpty()){
            here=row.fields.first().at;fail("未知或不适用字段 "+row.fields.firstKey(),"PFL100");
        }
    }
    int choice(QString key,const QStringList &list,int fallback=-1){
        auto v=get(key,list.value(fallback));
        int i=int(list.indexOf(v));
        if(i<0)fail(key+" 应为 "+list.join("|"));
        return i;
    }
    bool boolean(QString key,int fallback=-1){return choice(key,{"false","true"},fallback)!=0;}
    int integer(QString key,int minimum=1){
        auto s=get(key);bool ok;
        static const QRegularExpression digits("^-?[0-9]+$");
        int i=s.toInt(&ok);
        if(!digits.match(s).hasMatch() || !ok || i<minimum)fail("整数值超出范围 "+key);
        return i;
    }
    double decimal(QString s,bool negative=false){
        static const QRegularExpression re(R"(^-?[0-9]+(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?$)");
        bool ok;
        double n=s.toDouble(&ok);
        if(!ok || !re.match(s).hasMatch() || !std::isfinite(n) || (!negative && n<0))fail("无效数值 "+s);
        return n;
    }
    double number(QString key,double fallback=0){return has(key)?decimal(get(key)):fallback;}
    int duration(bool natural){
        auto s=get("duration","480min");
        // Exact decimal scaling avoids binary rounding rejecting legal values
        // such as 2.05h (123 minutes). Factors are small integers.
        auto exact=[&](QString body,int factor)->int{
            static const QRegularExpression form(R"(^[0-9]+(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?$)");
            if(!form.match(body).hasMatch())fail("无效数值 "+body);
            qsizetype expPos=body.indexOf('e');
            if(expPos<0)expPos=body.indexOf('E');
            QString mantissa=expPos<0?body:body.left(expPos);
            qint64 explicitExp=0;
            if(expPos>=0){
                auto tail=body.mid(expPos+1);
                bool negative=tail.startsWith('-');
                if(tail.startsWith('+') || tail.startsWith('-'))tail.remove(0,1);
                if(tail.size()>6)fail("工期指数超出范围");
                explicitExp=tail.toLongLong();
                if(negative)explicitExp=-explicitExp;
                if(explicitExp>100000 || explicitExp<-100000)fail("工期指数超出范围");
            }
            auto dot=mantissa.indexOf('.');
            auto integer=dot<0?mantissa:mantissa.left(dot);
            auto fraction=dot<0?QString():mantissa.mid(dot+1);
            QString digits=integer+fraction;
            qsizetype firstNonZero=0;
            while(firstNonZero<digits.size() && digits.at(firstNonZero)=='0')++firstNonZero;
            if(firstNonZero==digits.size())return 0;
            digits=digits.mid(firstNonZero);
            qint64 scale=qint64(fraction.size())-explicitExp;
            // Strip trailing zeros that are part of the decimal expansion.
            while(scale>0 && digits.endsWith('0')){digits.chop(1);--scale;}
            QByteArray reversed;
            reversed.reserve(digits.size()+8);
            int carry=0;
            for(qsizetype i=digits.size();i-->0;){
                int value=(digits.at(i).unicode()-'0')*factor+carry;
                reversed.append(char('0'+value%10));
                carry=value/10;
            }
            while(carry){reversed.append(char('0'+carry%10));carry/=10;}
            std::reverse(reversed.begin(),reversed.end());
            auto product=QString::fromLatin1(reversed);
            if(scale>0){
                if(scale>=product.size())fail("须为范围内的整分钟");
                for(qsizetype i=product.size()-scale;i<product.size();++i)
                    if(product.at(i)!='0')fail("须为范围内的整分钟");
                product.chop(scale);
            }else if(scale<0){
                qint64 zeros=-scale;
                if(zeros>10 || qsizetype(product.size())+zeros>10)fail("须为范围内的整分钟");
                product+=QString(qsizetype(zeros),'0');
            }
            while(product.size()>1 && product.startsWith('0'))product.remove(0,1);
            if(product.size()>10)fail("须为范围内的整分钟");
            bool ok=false;qint64 n=product.toLongLong(&ok);
            if(!ok || n>INT_MAX)fail("须为范围内的整分钟");
            return int(n);
        };
        for(auto [unit,factor]:std::initializer_list<std::pair<QString,int>>{{"min",1},{"wd",480},{"h",60},{"d",1440}}){
            if(!s.endsWith(unit))continue;
            if(unit=="d" && !natural)fail("d 仅用于自然时长");
            return exact(s.chopped(unit.size()),factor);
        }
        fail("未知工期单位");
    }
    QDate date(QString key){
        auto s=get(key);auto d=QDate::fromString(s,Qt::ISODate);
        if(!d.isValid() || d.toString(Qt::ISODate)!=s)fail("无效日期 "+key);
        return d;
    }
    QDateTime time(QString key,bool optional=false){
        if(optional && !has(key))return {};
        auto t=parseTime(get(key));
        if(!t.isValid())fail("无效民用时刻 "+key);
        return t;
    }
    Span span(){
        Span s{time("start"),time("finish")};
        if(s.start>s.finish)fail("结束早于开始");
        return s;
    }
    int id(QString key,QString allowed,bool declare=false){
        auto s=get(key);
        static const QRegularExpression re("^(XM|EV|[TCESRM])([1-9][0-9]*)$");
        auto match=re.match(s);
        auto p=match.captured(1);
        int n=match.captured(2).toInt();
        if(!n || !allowed.split('|').contains(p))fail("编号或类型错误 "+s,"PFL300");
        const auto &table=p=="XM"?symbols.methods:p=="M"?symbols.materials:(p=="T" || p=="EV")?symbols.tasks:symbols.resources;
        if(!declare && table.value(n)!=s)fail("引用未定义或类型错误 "+s,"PFL300");
        return n;
    }
    void optionalId(QString key,QString allowed,std::optional<int> &dest){if(has(key))dest=id(key,allowed);}
};
const QString resourceKinds="C|E|S|R";
void project(Reader &r,Input &input){
    auto &m=input.model;auto &o=input.options;
    input.name=r.get("name","",true,true);
    m.projectStart=r.time("start");
    o.optimizationGoal=optimizationGoal(r.get("objective","stable"));
    o.resourceLevelingMode=resourceLevelingMode(r.get("resource_leveling","delay"));
    if(r.has("required_finish"))o.requiredFinish=r.date("required_finish");
    if(r.has("data_date"))o.statusDate=r.date("data_date");
    if(r.has("crew_max_consecutive_days"))o.crewMaxConsecutiveDays=r.integer("crew_max_consecutive_days",0);
    auto hours=r.get("crew_max_daily_hours","8");
    if(hours!="none"){
        auto h=r.decimal(hours);require(h>0 && h<=24,"每日工时范围 (0,24]");
        try{WorkCalendar::dailyLimitSeconds(h);}catch(const std::invalid_argument &){r.fail("每日工时低于可表示精度");}
        o.crewMaxDailyHours=h;
    }
    if(!r.choice("pool",{"explicit","inferred"},0))m.availableResources.emplace();
}
void calendar(Reader &r,WorkCalendar &c){
    c.weekendWorking=r.choice("workdays",{weekdays,allDays},0)!=0;
    c.ignoreNoiseRestrictions=r.boolean("ignore_noise",0);
    if(r.has("sessions")){
        auto s=r.get("sessions");
        static const QRegularExpression re(R"(^[0-9]{2}:[0-9]{2}-[0-9]{2}:[0-9]{2}(?:,[0-9]{2}:[0-9]{2}-[0-9]{2}:[0-9]{2})*$)");
        if(!re.match(s).hasMatch() || s.contains("24:"))r.fail("无效工作时段");
        const auto entries=s.split(',');
        require(std::is_sorted(entries.cbegin(),entries.cend()),"工作时段须按开始时间排列");
        c.sessions=WorkCalendar::parseSessions(s);
        c.validate();
    }
}
bool readCatalog(Reader &r,const QString &s,Catalog &c){
    auto notes=[&]{return r.get("notes","",true,true);};
    auto trade=[&]{return r.get("trade","杂工",true);};
    auto order=[&]{return r.has("sort_order")?r.integer("sort_order",INT_MIN):0;};
    auto declare=[&](auto &table){
        int id=r.integer("@id");
        if(table.contains(id))r.fail("编号重复","PFL200");
        table[id].id=id;
        return id;
    };
    if(s=="TRADES"){
        auto name=r.name();
        if(c.trades.contains(name))r.fail("重复工种","PFL200");
        c.trades[name]={name,r.get("color",{},true,true),order()};
    }else if(s=="PROCESSES"){
        int id=declare(c.processes);
        c.processes[id]={id,r.name(),trade(),notes()};
        if(r.has("productivity")){
            auto &p=c.standards[id];
            p.mode=DurationMode::QuantityDriven;
            p.unitsPerCrewHour=r.number("productivity");
            p.unit=r.get("unit",{},true);
            p.efficiency=r.number("efficiency",1);
            require(p.unitsPerCrewHour>0 && p.efficiency>0 && p.efficiency<=1,"生产率或效率无效");
        }
    }else if(s=="WORK_STEPS"){
        auto &step=c.steps[declare(c.steps)];
        step.templateId=r.integer("process");
        step.name=r.name();
        step.type=activityType(r.get("type","work"));
        step.role=stepRole(r.get("role","execution"));
        step.defaultTrade=trade();
        step.durationMinutes=r.has("duration_minutes")?r.integer("duration_minutes",0):480;
        step.calendar=calendarType(r.get("calendar","working"));
        step.noisy=r.boolean("noisy",0);
        step.eventStatus=eventStatus(r.get("status","derived"));
        require(step.eventStatus==EventStatus::Derived || step.eventStatus==EventStatus::Pending,
                "模板步骤只允许 derived 或 pending，请在工程事件中填写预计或实际时刻");
        step.sortOrder=order();
        step.notes=notes();
    }else if(s=="PROCESS_LINKS" || s=="STEP_LINKS"){
        auto &links=s=="PROCESS_LINKS"?c.processLinks:c.stepLinks;
        auto &link=links[declare(links)];
        link.predecessor=r.integer("from");
        link.successor=r.integer("to");
        link.lagDays=r.number("lag_days");
        link.calendar=lagCalendar(r.get("calendar","calendar_day"));
        const QStringList categories{"process","material","drawing","inspection","handover","legal","logistics"};
        link.category=categories[r.choice("category",categories,0)];
        require(link.lagDays<=3650000,"间隔超限");
    }else if(s=="PATH_NODES"){
        int id=declare(c.nodes);
        c.nodes[id]={id,r.name(),pathNodeType(r.get("type","junction")),notes()};
    }else if(s=="PATH_SEGMENTS"){
        auto &edge=c.segments[declare(c.segments)];
        edge.name=r.name();
        edge.fromNodeId=r.integer("from");
        edge.toNodeId=r.integer("to");
        edge.direction=pathDirection(r.get("direction","two_way"));
        edge.travelMinutes=r.has("travel_minutes")?r.integer("travel_minutes",5):10;
        edge.resourceId=r.id("resource","R");
        edge.notes=notes();
    }else if(s=="ROUTES"){
        int id=declare(c.routes);
        c.routes[id]={id,r.name(),trade(),notes()};
        if(r.has("alternative"))c.routes[id].alternativeRouteId=r.integer("alternative");
    }else if(s=="ROUTE_STEPS"){
        auto &step=c.routeSteps[declare(c.routeSteps)];
        step.routeId=r.integer("route");
        step.segmentId=r.integer("segment");
        step.durationMinutes=r.integer("duration_minutes",5);
        step.demand=r.number("demand",1);
        step.reverse=r.boolean("reverse",0);
        step.sortOrder=order();
        require(step.demand>0,"需求须为正数");
    }else return false;
    return true;
}
void activity(Reader &r,Activity &a,bool event){
    if(r.has("process"))a.processTemplateId=r.integer("process");
    if(r.has("step"))a.workTemplateStepId=r.integer("step");
    r.optionalId("instance","T",a.templateInstanceId);
    if(r.has("route"))a.routeTemplateId=r.integer("route");
    a.name=r.name();r.optionalId("parent","T",a.parentId);
    a.earliestStart=r.time("earliest",true);
    if(r.has("priority"))a.priority=r.integer("priority",-INT_MAX);
    if(r.has("sort_order"))a.sortOrder=r.integer("sort_order",INT_MIN);
    a.manualOrder=r.boolean("manual_order",0);a.notes=r.get("notes","",true,true);
    a.calendar=calendarType(r.get("calendar","working"));
    a.trade=r.get("trade","杂工",true);
    if(event){
        a.type=ActivityType::Milestone;a.durationMinutes=0;
        a.eventStatus=eventStatus(r.get("status","derived"));a.eventTime=r.time("time",true);
        require(a.eventTime.isValid()==(a.eventStatus==EventStatus::Occurred || a.eventStatus==EventStatus::Planned),"仅已发生或预计事件必须设置时刻");
        return;
    }
    a.type=activityType(r.get("type","work"));
    require(a.type!=ActivityType::Milestone,"事件应在 EVENTS 声明");
    a.noisy=r.boolean("noisy",0);
    a.crewRequired=r.boolean("crew_required",a.type==ActivityType::Construction || a.type==ActivityType::Logistics);
    a.independentCrew=r.boolean("independent_crew",0);
    a.crewOccupancy=OccupancyMode(r.choice("crew_occupancy",{"full","productive"},1));
    a.spatialOccupancy=spatialOccupancy(r.get("spatial","reduce"));
    a.trafficReduction=r.number("traffic_reduction",1);
    auto &p=a.production;
    p.mode=DurationMode(r.choice("mode",modes,0));
    a.durationMinutes=r.duration(a.calendar==CalendarType::Elapsed || p.mode==DurationMode::Physical);
    if(usesProduction(p.mode)){
        p.quantity=r.number("quantity");p.unit=r.get("unit","",true);
        p.unitsPerCrewHour=r.number("productivity");p.efficiency=r.number("efficiency",1);
        if(p.mode==DurationMode::Estimate){
            require(a.type==ActivityType::Construction || a.type==ActivityType::Logistics,"估算仅用于施工或物流活动");
            a.durationMinutes=forecastMinutes(a).value();
        }
        else require(a.needsSharedCrew(),"工程量模式要求共享班组");
    }
}
void resource(Reader &r,Resource &v){
    v.name=r.name();v.type=resourceType(r.get("type"));
    require(resourceId(v)==r.row.at.entity,"资源类型和前缀不符");
    v.capacity=r.number("capacity",1);
    if(v.type==ResourceType::Crew){
        v.demand=r.number("crew_demand",1);
        require(v.demand>0,"班组容量需求须为正");
    }
    v.enabled=r.boolean("enabled",1);
    v.notes=r.get("notes","",true,true);v.isWorkface=r.boolean("is_workface",0);
    if(r.has("available_from"))v.availableFrom=r.date("available_from");
    if(r.has("available_until"))v.availableUntil=r.date("available_until");
    require(!v.availableUntil.isValid() || v.availableFrom<=v.availableUntil,"资源日期倒置");
    r.optionalId("activation","EV",v.activationEventId);r.optionalId("deactivation","EV",v.deactivationEventId);
    if(r.has("skills") && r.row.fields["skills"].quoted && r.row.fields["skills"].value=="[]")
        r.fail("空列表应使用不带引号的 []");
    auto skills=r.get("skills","[]",true);
    if(skills!="[]"){
        v.skills=skills.split(',');
        require(v.type==ResourceType::Crew && !v.skills.contains("") && !v.skills.removeDuplicates(),"无效或重复工种");
        v.skills.sort();
    }
}
void previous(Reader &r,Activity &a){
    if(r.has("start") || r.has("finish"))a.previousDates=r.span();
    r.optionalId("crew","C",a.previousCrewId);
    if(r.has("method")){
        a.previousMethod=r.id("method","XM");
        require(a.methods.contains(a.previousMethod),"基准方式不属于任务");
    }
    if(!r.has("intervals"))return;
    auto &parts=a.previousProductiveIntervals.emplace();
    auto list=r.get("intervals");
    if(list=="[]")return;
    for(auto pair:list.split(',')){
        auto times=pair.split('/');
        Span s{parseTime(times.value(0)),parseTime(times.value(1))};
        require(times.size()==2 && s.start.isValid() && s.finish>s.start &&
            (parts.isEmpty() || s.start>=parts.last().finish) &&
            (!a.previousDates || (s.start>=a.previousDates->start && s.finish<=a.previousDates->finish)),"历史区间无效");
        parts.append(s);
    }
}
void actual(Reader &r,ActivityExecution &x){
    x.status=ExecutionStatus(r.choice("status",executions));
    x.actualStart=r.time("start",true);x.actualFinish=r.time("finish",true);x.resumeAt=r.time("resume",true);
    if(r.has("completed"))x.completedQuantity=r.number("completed");
    if(r.has("remaining_minutes"))x.remainingDurationMinutes=r.integer("remaining_minutes");
    r.optionalId("crew","C",x.actualCrewId);
}
void checkGraph(const QMap<int,Activity> &tasks,const QVector<Dependency> &links,bool tree){
    QMap<int,QList<int>> next;QMap<int,int> count,depth;
    for(auto &t:tasks){
        count[t.id]+=0;
        if(tree && t.parentId){next[*t.parentId]<<t.id;++count[t.id];}
    }
    if(!tree)for(auto &d:links){next[d.predecessor]<<d.successor;++count[d.successor];}
    auto ready=count.keys(0);
    while(!ready.isEmpty()){
        int id=ready.takeLast();count.remove(id);
        if(tree && depth[id]>128)throw id;
        for(int child:next.value(id)){
            depth[child]=depth[id]+1;
            if(!--count[child])ready<<child;
        }
    }
    if(!count.isEmpty())throw count.firstKey();
}
}

void convert(const Document &records,ParseResult &out,Location root){
    Input input;
    auto &m=input.model;auto &site=m.site;auto &errors=out.diagnostics;
    Symbols names;
    CatalogLocations locations;
    QMap<int,Activity> tasks;
    QMap<int,Resource> resources;
    QMap<int,Material> materials;
    QMap<int,Location> actualAt,methodAtActual;
    QSet<int> summaries,used;
    QSet<QString> seen;
    Location siteAt=root;
    auto unique=[&](Reader &r,QString suffix=""){
        auto key=r.row.at.section+"/"+r.row.at.entity+"/"+suffix;
        if(seen.contains(key))r.fail("重复记录 "+key,"PFL200");
        seen.insert(key);
    };
    auto pass=[&](auto visit){
        for(const auto &row:records){
            Reader r(row,names);
            try{visit(r,row.at.section);}
            catch(const Diagnostic &d){errors.append(d);}
            catch(const std::invalid_argument &e){errors.append({r.here,"PFL500",QString::fromUtf8(e.what())});}
            if(errors.size()>=100)break;
        }
    };
    pass([&](Reader &r,QString s){
        if(s!="EXECUTION_MODES" && s!="TASKS" && s!="EVENTS" && s!="RESOURCES" && s!="MATERIALS")return;
        auto &table=s=="EXECUTION_MODES"?names.methods:s=="RESOURCES"?names.resources:s=="MATERIALS"?names.materials:names.tasks;
        int id=r.id("@id",s=="EXECUTION_MODES"?"XM":s=="TASKS"?"T":s=="EVENTS"?"EV":s=="MATERIALS"?"M":resourceKinds,true);
        if(table.contains(id))r.fail("编号冲突 "+table[id],"PFL200");
        table[id]=r.row.at.entity;
    });
    if(!errors.isEmpty())return;
    pass([&](Reader &r,QString s){
        if(s=="EXECUTION_MODES" || s=="MODE_REQUIREMENTS" || s=="MODE_SELECTION")return;
        if(s=="PROJECT")project(r,input);
        else if(s=="CALENDAR")calendar(r,m.calendar);
        else if(s=="CALENDAR_EXCEPTIONS"){
            unique(r);auto d=r.date("@date");m.calendar.exceptions[d]=r.boolean("working");
            if(r.has("name"))input.catalog.holidays[d]=r.get("name",{},true,true);
        }else if(s=="TASKS" || s=="EVENTS"){
            int id=r.id("@id","T|EV");auto &a=tasks[id];a.id=id;
            input.locations[id]=r.row.at;activity(r,a,s=="EVENTS");
            if(a.parentId)summaries.insert(*a.parentId);
        }else if(s=="RESOURCES"){
            int id=r.id("@id",resourceKinds);resources[id].id=id;resource(r,resources[id]);
        }else if(s=="MATERIALS"){
            int id=r.id("@id","M");siteAt=r.row.at;
            materials[id]={id,r.name(),r.get("unit",{},true),r.time("opening_at"),r.decimal(r.get("opening"),true)};
            require(!input.options.statusDate.isValid() || materials[id].openingAt<=civil(input.options.statusDate,m.calendar.sessions.first().first),"期初晚于基准时刻");
        }else if(s=="RESOURCE_AVAILABILITY" || s=="RESOURCE_CAPACITY"){
            auto &v=resources[r.id("@id",resourceKinds)];
            auto d=r.date("@date");unique(r,d.toString(Qt::ISODate));
            if(s=="RESOURCE_CAPACITY")v.dailyCapacity[d]=r.integer("capacity");
            else {
                v.availabilityExceptions[d]=r.boolean("available");
                if(r.has("name"))input.catalog.exceptions[{v.id,d}]=r.get("name",{},true,true);
            }
        }else {
            if(!readCatalog(r,s,input.catalog))return;
            locations[{s,r.row.at.entity.toInt()}]=r.row.at;
        }
        r.finish();
    });
    if(!m.projectStart.isValid() && errors.isEmpty())errors.append({root,"PFL100","缺少 PROJECT start"});
    if(!errors.isEmpty())return;
    auto boundary=civil(input.options.statusDate,m.calendar.sessions.first().first);
    m.site.materials=materials.values();
    for(const auto &edge:std::as_const(input.catalog.segments)){
        auto &resource=resources[edge.resourceId];
        if(resource.pathSegmentId || resource.type!=ResourceType::Access ||
           edge.fromNodeId==edge.toNodeId || !input.catalog.nodes.contains(edge.fromNodeId) ||
           !input.catalog.nodes.contains(edge.toNodeId)){
            errors.append({locations.value({"PATH_SEGMENTS",edge.id}),"PFL300","路段端点或通道绑定无效 "+QString::number(edge.id)});
            return;
        }
        resource.pathSegmentId=edge.id;
    }
    if(m.availableResources)m.availableResources=resources.values();
    QMap<int,QSet<QString>> methodNames;
    QMap<int,int> owners;
    QMap<QPair<int,int>,Location> equipmentAt;
    QMap<int,Location> methodAt;
    pass([&](Reader &r,QString s){
        if(s!="EXECUTION_MODES")return;
        int id=r.id("@id","XM");
        auto &a=tasks[r.id("task","T")];
        require(!summaries.contains(a.id) && (a.type==ActivityType::Construction || a.type==ActivityType::Logistics) &&
            (a.production.mode==DurationMode::Fixed || a.production.mode==DurationMode::QuantityDriven),"任务不支持施工方式");
        methodAt[a.id]=r.row.at;owners[id]=a.id;
        auto name=r.name();
        require(!methodNames[a.id].contains(name.trimmed()),"方式重名");
        methodNames[a.id].insert(name.trimmed());
        auto &v=a.methods[id];v.name=name;
        if(a.production.mode==DurationMode::Fixed){
            if(r.has("duration")){v.duration=r.duration(a.calendar==CalendarType::Elapsed);require(*v.duration>0,"方式工期须为正");}
        }else{
            if(r.has("productivity")){v.productivity=r.number("productivity");require(*v.productivity>0,"产量须为正");}
            if(r.has("efficiency")){v.efficiency=r.number("efficiency");require(*v.efficiency>0 && *v.efficiency<=1,"效率无效");}
        }
        if(a.needsSharedCrew() && r.has("trade")){v.trade=r.get("trade",{},true);require(!v.trade.trimmed().isEmpty(),"工种为空");}
        r.finish();
    });
    if(!errors.isEmpty())return;
    pass([&](Reader &r,QString s){
        auto leaf=[&](QString key="@id",QString allowed="T"){
            int id=r.id(key,allowed);
            require(!summaries.contains(id),"不能引用汇总任务");
            return id;
        };
        if(s=="DEPENDENCIES"){
            Dependency d;
            d.predecessor=leaf("@id","T|EV");r.get("@arrow");d.successor=leaf("@to","T|EV");
            unique(r,QString::number(d.successor));
            d.calendar=lagCalendar(r.get("calendar","calendar_day"));d.lagDays=r.number("lag_days");
            if(d.lagDays>3650000)r.fail("间隔超限");
            const QStringList categories{"process","material","drawing","inspection","handover","legal","logistics"};
            const QStringList sources{"manual","process_template","work_template","workface_flow","route_template"};
            d.category=categories[r.choice("category",categories,0)];d.sourceType=sources[r.choice("source",sources,0)];
            m.dependencies.append(d);
        }else if(s=="MODE_REQUIREMENTS"){
            int id=r.id("@id","XM");
            auto v=resources.value(r.id("@resource","E"));
            require(v.type==ResourceType::Equipment,"仅支持设备");
            used.insert(v.id);unique(r,resourceId(v));
            equipmentAt[{id,v.id}]=r.here;
            v.demand=r.number("demand",1);require(v.demand>0,"需求须为正");
            v.occupancy=OccupancyMode(r.choice("occupancy",{"full","productive"},0));
            tasks[owners[id]].methods[id].requirements.append(v.requirement());
        }else if(s=="MODE_SELECTION"){
            unique(r);auto &a=tasks[leaf()];
            require(!a.methods.isEmpty(),"任务没有施工方式");
            a.selection.policy=ModePolicy(r.choice("policy",{"auto","prefer","locked"}));
            if(a.selection.policy!=ModePolicy::Auto){
                a.selection.method=r.id("method","XM");
                require(a.methods.contains(a.selection.method),"方式不属于任务");
            }
        }else if(s=="REQUIREMENTS"){
            // Split work keeps shared bindings on the parent for editing. Only leaves consume capacity.
            auto &a=tasks[r.id("@id","T")];auto v=resources.value(r.id("@resource",resourceKinds));
            unique(r,resourceId(v));used.insert(v.id);
            require(v.type!=ResourceType::Crew,"共享班组由引擎分配");
            v.demand=r.number("demand",1);require(v.demand>0,"需求须为正数");
            v.occupancy=OccupancyMode(r.choice("occupancy",occupations,0));
            if(v.occupancy==OccupancyMode::StartPhase || v.occupancy==OccupancyMode::FinishPhase)v.phaseMinutes=r.integer("phase_minutes");
            if(v.occupancy==OccupancyMode::UntilReleaseEvent)v.releaseEventId=r.id("release","EV");
            if(m.availableResources)a.requirements.append(v.requirement());else a.resources.append(v);
        }else if(s=="ACTUALS"){
            unique(r);auto &a=tasks[leaf()];actualAt[a.id]=r.row.at;
            methodAtActual[a.id]=r.has("actual_method")?r.row.fields.value("actual_method").at:r.row.at;
            actual(r,a.execution);
            if(r.has("actual_method")){
                a.actualMethod=r.id("actual_method","XM");
                require(a.methods.contains(a.actualMethod) && a.execution.actualStart.isValid(),"实际方式无效");
            }
        }else if(s=="ACTUAL_WORK" || s=="ACTUAL_OCCUPANCY"){
            auto &a=tasks[leaf()];auto &x=a.execution;
            int id=s=="ACTUAL_WORK"?0:r.id("@resource",resourceKinds);
            auto &parts=id?x.actualOccupancy[id]:x.actualWorkIntervals;
            if(id){
                double amount=r.number("demand",1);
                require(amount>0 && (parts.isEmpty() || x.actualDemand.value(id,1)==amount),"实际占用量须为正且同一任务资源一致");
                if(amount!=1)x.actualDemand[id]=amount;
            }
            auto span=r.span();
            require(span.finish>span.start && (parts.isEmpty() || span.start>=parts.last().finish),"实际区间须有序且不重叠");
            parts.append(span);actualAt[a.id]=r.row.at;
        }else if(s=="PREVIOUS_PLAN"){
            unique(r);previous(r,tasks[r.id("@id","T|EV")]);
        }else if(s.startsWith("SPACE_")){
            siteAt=r.row.at;SpaceRule rule;
            if(s=="SPACE_STATE")rule.confirmedAt=r.time("at");
            else rule.taskId=leaf("@id","T|EV");
            rule.spaceId=r.id(rule.taskId?"@resource":"@id","S|R");
            auto type=resources[rule.spaceId].type;
            require(type==ResourceType::Workface || type==ResourceType::Access,"要求作业面或通道");
            require(!boundary.isValid() || rule.confirmedAt<=boundary,"确认时间晚于基准时刻");
            int found=0;
            for(auto key:flags)if(r.has(key)){
                ++found;rule.flag=SpaceFlag(flags.indexOf(key));rule.value=r.boolean(key);
            }
            require(found==1,"每行须有一个空间属性");
            (s=="SPACE_CONDITIONS"?site.spaceRequirements:site.spaceChanges).append(rule);
        }else if(s=="DELIVERIES" || s=="ACTUAL_CONSUMPTION" || s=="MATERIAL_DEMANDS"){
            siteAt=r.row.at;StockEntry entry;
            if(s=="DELIVERIES"){
                entry.kind=StockKind(r.choice("status",deliveries));
                if(r.has("source"))entry.taskId=r.id("source","EV");
            }else{
                entry.kind=s=="ACTUAL_CONSUMPTION"?StockKind::Consumed:StockKind::Demand;
                entry.taskId=leaf();
            }
            entry.materialId=r.id(s=="DELIVERIES"?"@id":"@material","M");
            entry.quantity=r.decimal(r.get("quantity"));require(entry.quantity>0,"数量必须为正");
            entry.unit=r.get("unit",{},true);
            require(materials[entry.materialId].unit==entry.unit,"材料单位不匹配");
            entry.time=r.time("time",true);
            if(entry.kind==StockKind::Expected)require(entry.time.isValid()!=bool(entry.taskId),"预计时间与来源事件二选一");
            else if(entry.kind==StockKind::Consumed || entry.kind==StockKind::Received)
                require(entry.time.isValid() && (!boundary.isValid() || entry.time<=boundary),"实际时间缺失或晚于基准时刻");
            else require(!entry.time.isValid(),"此类记录不能有时刻");
            site.stock.append(entry);
        }else return;
        r.finish();
    });
    if(!errors.isEmpty())return;
    if(!m.availableResources && used.size()!=resources.size())errors.append({root,"PFL500","推导资源池要求所有资源均有需求"});
    for(bool tree:{true,false}){
        try{checkGraph(tasks,m.dependencies,tree);}
        catch(int id){errors.append({input.locations[id],"PFL500",tree?"父级循环或层级超过 128":"FS 关系循环"});}
    }
    for(auto &a:tasks){
        try{
            if(summaries.contains(a.id))require(a.production.mode==DurationMode::Fixed,"汇总不能设置生产率");
            else if(a.type!=ActivityType::Milestone)require(a.durationMinutes>0,"末级活动工期须为正");
            for(auto [method,v]:a.methods.asKeyValueRange()){
                std::sort(v.requirements.begin(),v.requirements.end(),[](auto &x,auto &y){return x.resourceId<y.resourceId;});
                for(const auto &q:v.requirements){
                    auto same=[&](auto &resource){return resource.resourceId==q.resourceId;};
                    if(std::any_of(a.requirements.cbegin(),a.requirements.cend(),same) ||
                       std::any_of(a.resources.cbegin(),a.resources.cend(),[&](auto &resource){return resource.id==q.resourceId;}))
                        errors.append({equipmentAt[{method,q.resourceId}],"PFL500","专属设备与共同需求重复"});
                }
            }
            if(a.methods.size()==1)errors.append({methodAt[a.id],"PFL500","施工方式至少两项"});
            if(!a.methods.isEmpty() && a.execution.actualStart.isValid() &&
               (!a.actualMethod || (a.selection.policy==ModePolicy::Locked && a.selection.method!=a.actualMethod)))
                errors.append({methodAtActual.value(a.id,input.locations[a.id]),"PFL500",
                    a.actualMethod?"actual_method 与锁定冲突":"实绩缺少 actual_method"});
            a.execution.validate(boundary);forecastMinutes(a);
            std::sort(a.requirements.begin(),a.requirements.end(),[](auto &x,auto &y){return x.resourceId<y.resourceId;});
            std::sort(a.resources.begin(),a.resources.end(),[](auto &x,auto &y){return x.id<y.id;});
        }catch(const std::invalid_argument &e){
            errors.append({actualAt.value(a.id,input.locations[a.id]),"PFL500",QString::fromUtf8(e.what())});
        }
    }
    if(!errors.isEmpty())return;
    if(!names.methods.isEmpty() && !m.availableResources)m.availableResources=resources.values();
    m.tasks=tasks.values();
    try{compileCatalog(input,locations);}
    catch(Diagnostic d){if(d.at.file.isEmpty())d.at.file=root.file;errors.append(d);return;}
    try{checkGraph(tasks,m.dependencies,false);}
    catch(int id){errors.append({input.locations[id],"PFL500","模板生成 FS 关系循环"});return;}
    std::sort(m.dependencies.begin(),m.dependencies.end(),[](auto &a,auto &b){
        return std::tie(a.predecessor,a.successor)<std::tie(b.predecessor,b.successor);
    });
    try{SchedulingEngine::normalize(m,input.options);}
    catch(const std::invalid_argument &e){errors.append({siteAt,"PFL500",QString::fromUtf8(e.what())});return;}
    out.input=std::move(input);
}
}
