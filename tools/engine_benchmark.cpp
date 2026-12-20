#include "planforge/text/pfl.h"
#include <QDataStream>
#include <QIODevice>
#include "../src/engine_profile.h"
#include "planforge/result_codec.h"
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QScopedValueRollback>
#include <random>
#ifdef Q_OS_UNIX
#include <sys/resource.h>
#endif
#include "planforge/scheduler.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <psapi.h>
#endif
#include <QFile>

using namespace pf;
namespace {
ScheduleModel scenario(int size,bool dense=false,bool site=false){
    ScheduleModel m;
    m.projectStart=civil(QDate(2026,11,2),QTime(8,0));
    Resource shared;
    shared.id=1;
    shared.type=site?ResourceType::Workface:ResourceType::Equipment;
    if(dense || site)m.availableResources=QVector<Resource>{shared};
    if(site){
        Activity delivery;
        delivery.id=size+1;
        delivery.durationMinutes=0;
        delivery.type=ActivityType::Milestone;
        delivery.eventStatus=EventStatus::Planned;
        delivery.eventTime=m.projectStart.addDays(1);
        m.tasks.append(delivery);
        m.site.materials={{1,"砂浆","袋",m.projectStart,0}};
        m.site.stock={{1,StockKind::Expected,double(size),"袋",{},delivery.id}};
        m.site.spaceChanges={{1,SpaceFlag::Accessible,true,delivery.id,{}}};
    }
    for(int i=1;i<=size;++i){
        Activity task;
        task.id=i;
        task.durationMinutes=30;
        if(dense)task.requirements.append(shared.requirement());
        else if(i>1)m.dependencies.append({i-1,i});
        if(site){
            m.site.spaceRequirements.append({1,SpaceFlag::Accessible,true,i,{}});
            m.site.stock.append({1,StockKind::Demand,1,"袋",{},i});
        }
        m.tasks.append(task);
    }
    return m;
}
ScheduleModel generate(QString name,int n,int seed){
    if(name=="floors"){
        auto m=scenario(n);
        m.dependencies.clear();
        m.availableResources.emplace();
        for(int i=1;i<=3;++i){
            Resource crew;
            crew.id=i;crew.type=ResourceType::Crew;crew.skills={QString::number(i)};
            m.availableResources->append(crew);
        }
        Resource lift;
        lift.id=4;lift.type=ResourceType::Equipment;lift.capacity=2;
        lift.dailyCapacity[m.projectStart.date()]=1;
        m.availableResources->append(lift);
        for(auto &a:m.tasks){
            int floor=(a.id-1)%3,stage=(a.id-1)/3;
            a.crewRequired=true;
            a.trade=QString::number(1+stage%3);
            a.requirements={lift.requirement()};
            a.durationMinutes=15*(1+(stage+floor)%4);
            if(stage)m.dependencies.append({a.id-3,a.id});
        }
        return m;
    }
    if(name.startsWith("chain"))return scenario(n);
    if(name=="dense_equipment")return scenario(n,true);
    if(name=="event_stock_space")return scenario(n,false,true);
    if(name=="reverse_chain"){
        auto m=scenario(n,false,true);
        m.dependencies.clear();
        m.site.spaceChanges.clear();
        m.site.spaceRequirements.clear();
        auto &delivery=m.tasks.first();
        delivery.eventStatus=EventStatus::Derived;
        delivery.eventTime={};
        // Task i learns its opening from i+1 after its own turn has passed.
        for(int i=1;i<=n;++i){
            if(i>1){
                Resource face;face.id=i;face.type=ResourceType::Workface;
                m.availableResources->append(face);
            }
            m.site.spaceChanges.append({i,SpaceFlag::Accessible,true,i+1,{}});
            m.site.spaceRequirements.append({i,SpaceFlag::Accessible,true,i,{}});
        }
        return m;
    }
    if(name=="reverse" || name=="pending"){
        auto m=scenario(n,false,true);
        m.dependencies.clear();
        auto &delivery=m.tasks.first();
        delivery.eventStatus=name=="reverse"?EventStatus::Derived:EventStatus::Pending;
        delivery.eventTime={};
        return m;
    }
    auto m=scenario(n);
    m.dependencies.clear();
    std::mt19937 rng(seed);
    if(name.startsWith("crew") || name=="mixed_modes"){
        m.availableResources.emplace();
        const int crews=name=="mixed_modes"?2:name.mid(4).toInt();
        for(int id=1;id<=crews;++id){
            Resource r;r.id=id;r.type=ResourceType::Crew;r.skills={"杂工"};
            m.availableResources->append(r);
        }
    }
    if(name=="calendar")for(int i=0;i<365;i+=9)m.calendar.exceptions[m.projectStart.date().addDays(i)]=false;
    Resource machine;machine.id=1;machine.type=ResourceType::Equipment;
    machine.capacity=n;
    if(name=="overlap")m.availableResources=QVector<Resource>{machine};
    for(auto &t:m.tasks){
        int i=t.id;
        if(name=="layered" && i>32){
            for(int offset:{0,1,2,3}){
                int prior=32*((i-1)/32-1)+1;
                m.dependencies.append({prior+(i-1+offset)%32,i});
            }
        }
        if(name=="dag" && i>1){
            m.dependencies.append({int(rng()%(i-1))+1,i});
            t.priority=int(rng()%10);
        }
        if(name=="overlap"){
            machine.demand=(1+i%3)*0.25;
            t.durationMinutes=5*(1+int(rng()%80));
            t.requirements={machine.requirement()};
        }
        if(name.startsWith("crew"))t.crewRequired=true;
        if(name=="calendar")t.durationMinutes=480*100;
        if(name=="mixed_modes"){
            t.crewRequired=true;
            t.previousCrewId=1+int(rng()%2);
            auto start=m.projectStart.addDays((i-1)/12).addSecs(((i-1)%12)*1800);
            t.previousDates=Span{start,start.addSecs(1800)};
            t.previousMethod=3*i;
            if(i%4==0)t.selection={ModePolicy::Locked,3*i};
            else if(i%4==1)t.selection={ModePolicy::Prefer,3*i+1};
        }
        if(name.endsWith("modes"))for(int j=0;j<3;++j){
            auto &v=t.methods[3*i+j];
            v.name=QString::number(j);
            v.duration=30-j*5;
        }
    }
    return m;
}
ScheduleModel fixture(QString name,int n,int seed){
    auto m=generate(name,n,seed);
    for(auto &task:m.tasks)task.name=QString("Activity %1").arg(task.id);
    if(m.availableResources)for(auto &r:*m.availableResources)r.name=QString("Resource %1").arg(r.id);
    return m;
}
qint64 peak(){
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS counters{};
    if(GetProcessMemoryInfo(GetCurrentProcess(),&counters,sizeof counters))
        return qint64(counters.PeakWorkingSetSize);
#endif
#ifdef Q_OS_UNIX
    struct rusage usage{};
    if(!getrusage(RUSAGE_SELF,&usage)){
#ifdef Q_OS_MACOS
        return usage.ru_maxrss;
#else
        return usage.ru_maxrss*1024LL;
#endif
    }
#endif
    return -1;
}
template<class T> QJsonValue metric(std::optional<T> v){
    return v?QJsonValue(*v):QJsonValue(QJsonValue::Null);
}
bool measure(QString name,int n,int seed,ScheduleOptions o,int repeats){
    ScheduleModel m;
    if(name=="input"){
        QFile file;
        if(!file.open(stdin,QIODevice::ReadOnly))return false;
        auto parsed=text::parse(file.readAll());
        if(!parsed.input)return false;
        m=parsed.input->model;
        auto settings=parsed.input->options;
        settings.maxCandidates=o.maxCandidates;
        settings.timeoutMs=o.timeoutMs;
        settings.profile=o.profile;
        settings.searchSeed=o.searchSeed;
        settings.adaptive=o.adaptive;
        settings.excludedOperator=o.excludedOperator;
        settings.stagnationLimit=o.stagnationLimit;
        if(o.optimizationGoal!=OptimizationGoal::Stable)settings.optimizationGoal=o.optimizationGoal;
        o=settings;
        n=int(m.tasks.size());
    }else m=fixture(name,n,seed);
    const QStringList statuses{"feasible","partial","infeasible","diagnostic","invalid","cancelled"};
    const bool partial=name=="pending";
    const bool pure=name.startsWith("chain") || name=="wide" || name=="dag" || name=="layered";
    text::Input input;
    input.model=m;
    input.options=o;
    const auto canonical=text::encode(input);
    const auto digest=QCryptographicHash::hash(canonical,QCryptographicHash::Sha256).toHex();
    for(int i=repeats>1?0:1;i<=repeats;++i){
        engine::Profile p;
        QScopedValueRollback guard(engine::profile,&p);
        QElapsedTimer timer;
        timer.start();
        const auto r=SchedulingEngine::calculate(m,o);
        auto ms=timer.nsecsElapsed()/1e6;
        timer.restart();
        QByteArray payload;
        QString archiveError;
        try{payload=checkedSchedule(r);}
        catch(const std::exception &e){archiveError=QString::fromUtf8(e.what());}
        auto serialization=timer.nsecsElapsed()/1e6;
        const auto &v=r.objectives;
        const auto &s=r.search;
        qint64 segments=0;
        for(const auto &resources:r.occupancy)for(const auto &parts:resources)segments+=parts.size();
        qsizetype modeCount=0;
        for(const auto &a:m.tasks)modeCount+=a.methods.size();
        QJsonArray pending;
        QJsonObject priorities;
        for(const auto &a:m.tasks)if(r.pendingTaskIds.contains(a.id))
            priorities[QString::number(a.id)]=a.priority;
        auto ids=r.pendingTaskIds.values();std::sort(ids.begin(),ids.end());
        for(int id:ids)pending.append(id);
        const bool timeout=r.termination=="timeout";
        const bool unknown=timeout && o.timeoutMs && !r.verified && r.status==ScheduleStatus::Invalid;
        const bool validated=r.verified>0 && r.violations.isEmpty() && r.publishable();
        const bool expected=name=="input" || (partial?r.status==ScheduleStatus::Partial:r.isComplete());
        bool ok=unknown || (validated && expected);
        QDateTime realFinish;
        QJsonObject actuals;
        for(const auto &task:m.tasks){
            if(task.type!=ActivityType::Milestone)
                realFinish=std::max(realFinish,r.dates.value(task.id).finish);
            if(r.actuals.contains(task.id)){
                const auto facts=r.actuals.value(task.id);
                actuals[QString::number(task.id)]=QJsonArray{facts.actualStart.toString(Qt::ISODate),
                                                           facts.actualFinish.toString(Qt::ISODate)};
            }
        }
        if(!timeout && name=="reverse_chain" && p.passes<n+1)ok=false;
        // Hash all persisted semantics, including ordered blocking evidence.
        // Remove clock readings and canonicalize unordered sets independently.
        auto stable=r;
        stable.search.elapsedMs=0;
        auto impossible=stable.impossible.values();
        std::sort(impossible.begin(),impossible.end());
        stable.pendingTaskIds.clear();
        stable.impossible.clear();
        QByteArray quality;
        QDataStream results(&quality,QIODevice::WriteOnly);
        results.setVersion(QDataStream::Qt_6_0);
        results<<ids<<impossible<<encodeSchedule(stable);
        auto signature=QCryptographicHash::hash(quality,QCryptographicHash::Sha256).toHex();
        QJsonObject row{{"scenario",name},{"activity_finish",realFinish.toString(Qt::ISODate)},{"actuals",actuals},{"size",n},{"seed",seed},{"sample",i},{"tasks",m.tasks.size()},
            {"quality_digest",QString::fromLatin1(signature)},{"kind",pure?"synthetic":"engineering"},{"input_digest",QString::fromLatin1(digest)},
            {"fixture_version",2},{"build_id",PF_BENCH_BUILD},{"solve_ok",validated},{"expectation_ok",expected && (timeout || name!="reverse_chain" || p.passes>=n+1)},
            {"roundtrip_ok",archiveError.isEmpty()},{"archive_error",archiveError},
            {"algorithm",o.profile==SearchProfile::Alns?"p2-alns":o.profile==SearchProfile::Portfolio?"p1-portfolio":"p0-sweep-heap-v2"},
            {"route",s.route},{"ready_rule",s.readyRule},{"first_feasible_ms",s.firstFeasibleNs<0?-1:s.firstFeasibleNs/1e6},
            {"process_bound",s.processLowerBound.toString(Qt::ISODate)},
            {"config_digest",QString::fromLatin1(text::fingerprint(input).toHex())},{"build",PF_BUILD},{"compiler",PF_COMPILER},{"qt",qVersion()},
            {"platform",QSysInfo::prettyProductName()},{"cpu",QSysInfo::currentCpuArchitecture()},
            {"threads",1},{"goal",token(o.optimizationGoal)},{"budget",o.maxCandidates},{"timeout_ms",o.timeoutMs},
            {"elapsed_ms",ms},{"search_ms",s.searchNs/1e6},{"finalize_ms",s.finalizeNs/1e6},
            {"normalize_ms",p.normalize/1e6},{"compile_ms",p.compile/1e6},{"order_ms",p.order/1e6},
            {"slot_search_ms",p.slot/1e6},{"validation_ms",p.validation/1e6},{"evaluation_ms",p.evaluation/1e6},
            {"analyze_ms",p.analyze/1e6},{"serialization_ms",serialization},{"serialized_bytes",payload.size()},
            {"peak_rss_bytes",peak()},{"edges",m.dependencies.size()},{"segments",segments},
            {"resources",m.availableResources?m.availableResources->size():0},{"crews",m.availableResources?int(std::count_if(m.availableResources->cbegin(),m.availableResources->cend(),[](const Resource &r){return r.type==ResourceType::Crew;})):0},
            {"capacity_queries",p.queries},{"overlaps",p.overlaps},{"jumps",p.jumps},{"passes",p.passes},
            {"modes",modeCount},{"combinations",r.combinations},{"iterations",s.iterations},
            {"status",statuses.value(int(r.status))},{"termination",r.termination},{"verified",r.verified},
            {"candidates",r.candidates},{"valid",s.valid},{"unique",p.specs.size()},{"duplicates_skipped",s.duplicatesSkipped},
            {"pending",v.pending},{"pending_ids",pending},{"pending_priorities",priorities},{"scheduled",v.scheduled},{"finish",v.finish.toString(Qt::ISODate)},
            {"subset_finish",v.subsetFinish.toString(Qt::ISODate)},{"switches",v.switches},{"idle_ms",metric(v.crewIdleMs)},
            {"start_deviation_ms",metric(v.startDeviationMs)},{"finish_deviation_ms",metric(v.finishDeviationMs)},
            {"crew_changes",metric(v.crewChanges)},{"violations",r.violations.size()},{"dropped_conflicts",s.droppedConflicts}};
        if(o.profile==SearchProfile::Alns){
            QJsonObject operators;
            for(auto [key,state]:s.operators.asKeyValueRange())
                operators[key]=QJsonObject{{"selected",state.selected},{"verified",state.verified},
                    {"valid",state.valid},{"improved",state.improved},{"weight",state.weight}};
            row["operators"]=operators;
            row["adaptive"]=o.adaptive;
            row["exclude"]=o.excludedOperator;
            row["search_seed"]=o.searchSeed;
            row["stagnation_limit"]=o.stagnationLimit;
            row["first_alns_improvement_ms"]=s.firstImprovementNs<0?-1:s.firstImprovementNs/1e6;
        }
        ok=ok && archiveError.isEmpty();
        if(i || !ok)puts(QJsonDocument(row).toJson(QJsonDocument::Compact).constData());
        if(!ok)return false;
    }
    return true;
}
}
int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addOption({"alns","Deepen portfolio with adaptive neighborhoods"});
    cli.addOption({"fixed","Disable adaptive weights"});
    cli.addOption({"exclude","Exclude one neighborhood","operator"});
    cli.addOption({"continuity","Use continuity objective"});
    cli.addOption({"portfolio","Enable deterministic portfolio"});
    cli.addOption({"earliest","Use earliest finish objective"});
    cli.addOption({"stdin","Read a PFL model from stdin (preserves project settings except explicit benchmark overrides)"});
    cli.addOption({"dump-input","Print the canonical PFL for one scenario"});
    const QStringList defaults{"chain_1k","chain_10k","dense_equipment","event_stock_space"};
    const QMap<QString,int> sizes{{"chain_1k",1000},{"chain_10k",10000},{"dense_equipment",200},{"event_stock_space",300},
        {"floors",30},{"wide",1000},{"dag",1000},{"layered",1000},{"crew1",100},{"crew4",100},{"crew16",100},{"calendar",50},{"reverse",100},
        {"reverse_chain",32},{"mixed_modes",20},{"pending",10},{"modes",10},{"overlap",200}};
    cli.addOption({"scenario",sizes.keys().join(", "),"name"});
    for(QString key:{"size","seed","search-seed","stagnation","candidates","timeout-ms","repeat"})cli.addOption({key,key,"integer"});
    cli.process(app);
    auto number=[&](QString key,int fallback,int minimum=1){
        if(!cli.isSet(key))return fallback;
        bool ok=false;
        int value=cli.value(key).toInt(&ok);
        if(!ok || value<minimum || value>1000000)cli.showHelp(2);
        return value;
    };
    ScheduleOptions o;
    if(cli.isSet("portfolio"))o.profile=SearchProfile::Portfolio;
    if(cli.isSet("alns"))o.profile=SearchProfile::Alns;
    o.searchSeed=number("search-seed",42,0);
    o.stagnationLimit=number("stagnation",128);
    o.adaptive=!cli.isSet("fixed");
    o.excludedOperator=cli.value("exclude");
    if(!QStringList{"","chain","capacity","mode","crew","random"}.contains(o.excludedOperator))cli.showHelp(2);
    if(cli.isSet("continuity"))o.optimizationGoal=OptimizationGoal::Continuity;
    if(cli.isSet("earliest"))o.optimizationGoal=OptimizationGoal::Earliest;
    o.maxCandidates=number("candidates",32);
    o.timeoutMs=number("timeout-ms",0,0);
    if(cli.isSet("stdin"))return measure("input",0,0,o,number("repeat",1))?0:1;
    if(cli.isSet("dump-input")){
        const auto name=cli.value("scenario");
        if(!sizes.contains(name))cli.showHelp(2);
        text::Input input;
        input.model=fixture(name,number("size",sizes[name]),number("seed",42,0));
        input.options=o;
        const auto bytes=text::encode(input);
        return fwrite(bytes.constData(),1,bytes.size(),stdout)==size_t(bytes.size())?0:1;
    }
    bool ok=true;
    for(const auto &name:cli.isSet("scenario")?QStringList{cli.value("scenario")}:defaults){
        if(!sizes.contains(name))cli.showHelp(2);
        ok&=measure(name,number("size",sizes[name]),number("seed",42,0),o,number("repeat",1));
    }
    return ok?0:1;
}
