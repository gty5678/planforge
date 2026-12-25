#include "planforge/result_codec.h"
#include "../src/text/common.h"
#include "report_test.h"
#include "planforge/text/pfl.h"
#include "planforge/text/project_document.h"
#include <QtTest>
#include <QSaveFile>
#include <tuple>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <thread>
#endif
using namespace pf;
using namespace pf::text;
namespace {
QByteArray sample(QString file){
    QFile f(QString(EXAMPLES_DIR)+file+".pfl");
    if(!f.open(QIODevice::ReadOnly))return {};
    return f.readAll();
}
QByteArray header="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-10-01T08:00\n";
QByteArray readRaw(const QString &path){QFile file(path);return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray();}
bool atomicWrite(const QString &path,const QByteArray &data){
    QSaveFile out(path);out.setDirectWriteFallback(false);
    return out.open(QIODevice::WriteOnly) && out.write(data)==data.size() && out.commit();
}
struct SaveHookReset {
    ~SaveHookReset(){ProjectDocument::saveRaceHook={};ProjectDocument::saveCommitHook={};ProjectDocument::saveRecoveryHook={};}
};
}
// Compare input fields independently of the writer and of whether a particular
// scheduling candidate happens to exercise each option.
namespace {
auto resourceFields(const Resource &v){
    return std::tie(v.id,v.name,v.type,v.capacity,v.demand,v.enabled,v.skills,v.availabilityExceptions,
        v.activationEventId,v.deactivationEventId,v.pathSegmentId,v.availableFrom,v.availableUntil,v.isWorkface,v.notes,
        v.dailyCapacity,v.occupancy,v.phaseMinutes,v.releaseEventId);
}
auto activityFields(const Activity &a){
    const auto &x=a.execution;const auto &p=a.production;
    return std::tie(a.id,a.name,a.durationMinutes,a.parentId,a.calendar,a.type,a.eventStatus,a.eventTime,
        a.earliestStart,a.noisy,a.trade,a.notes,a.priority,a.sortOrder,a.spatialOccupancy,a.trafficReduction,
        a.crewRequired,a.previousDates,a.previousCrewId,a.previousProductiveIntervals,a.manualOrder,
        a.independentCrew,a.crewOccupancy,a.processTemplateId,a.workTemplateStepId,a.templateInstanceId,a.routeTemplateId,p.mode,p.quantity,p.unit,p.unitsPerCrewHour,p.efficiency,
        x.status,x.actualStart,x.actualFinish,x.resumeAt,x.remainingDurationMinutes,x.completedQuantity,
        x.actualWorkIntervals,x.actualCrewId,x.actualOccupancy,x.actualDemand);
}
template<class Rows,class Project>
bool sameRows(const Rows &a,const Rows &b,Project fields){
    return std::equal(a.cbegin(),a.cend(),b.cbegin(),b.cend(),[&](auto &x,auto &y){return fields(x)==fields(y);});
}
void sameInput(const Input &a,const Input &b){
    auto settings=[](const Input &v){
        auto &c=v.model.calendar;auto &o=v.options;
        return std::tie(v.name,v.model.projectStart,c.sessions,c.exceptions,c.weekendWorking,
            c.ignoreNoiseRestrictions,o.optimizationGoal,o.statusDate,o.crewMaxDailyHours,o.crewMaxConsecutiveDays,o.resourceLevelingMode);
    };
    QVERIFY(settings(a)==settings(b));
    auto &l=a.model;auto &r=b.model;
    QCOMPARE(bool(l.availableResources),bool(r.availableResources));
    if(l.availableResources)QVERIFY(sameRows(*l.availableResources,*r.availableResources,resourceFields));
    QVERIFY(sameRows(l.tasks,r.tasks,activityFields));
    for(int i=0;i<l.tasks.size();++i)QVERIFY(sameRows(l.tasks[i].requirements,r.tasks[i].requirements,[](auto &q){
        return std::tie(q.resourceId,q.demand,q.occupancy,q.phaseMinutes,q.releaseEventId);
    }));
    for(int i=0;i<l.tasks.size();++i)QVERIFY(sameRows(l.tasks[i].resources,r.tasks[i].resources,resourceFields));
    QVERIFY(sameRows(l.dependencies,r.dependencies,[](auto &d){
        return std::tie(d.predecessor,d.successor,d.lagDays,d.calendar,d.category,d.sourceType,d.templateRelationId,d.workTemplateStepRelationId);
    }));
    auto space=[](auto &s){return std::tie(s.spaceId,s.flag,s.value,s.taskId,s.confirmedAt);};
    QVERIFY(sameRows(l.site.spaceChanges,r.site.spaceChanges,space));
    QVERIFY(sameRows(l.site.spaceRequirements,r.site.spaceRequirements,space));
    QVERIFY(sameRows(l.site.materials,r.site.materials,[](auto &m){
        return std::tie(m.id,m.name,m.unit,m.openingAt,m.openingStock);
    }));
    QVERIFY(sameRows(l.site.stock,r.site.stock,[](auto &s){
        return std::tie(s.materialId,s.kind,s.quantity,s.unit,s.time,s.taskId);
    }));
}
// Inverse-map the typed model, independently of source offsets and references().
void sameAfterRename(const Input &original,Input renamed,Symbol symbol,int next){
    auto type=symbol.first;
    if(type=="TASKS" || type=="EVENTS")type="activity";
    auto id=symbol.second;
    while(id.front().isLetter())id.remove(0,1);
    int old=id.toInt();
    auto map=[&](QString group,auto &value){if(type==group && value==next)value=old;};
    auto rekey=[&](QString group,auto &values){
        if(type==group && values.contains(next)){
            auto v=values.take(next);
            values.insert(old,v);
        }
    };
    auto sort=[](auto &items){
        std::sort(items.begin(),items.end(),[](auto &a,auto &b){return a.id<b.id;});
    };
    auto resource=[&](Resource &r){
        map("RESOURCES",r.id);map("activity",r.activationEventId);map("activity",r.deactivationEventId);
        map("activity",r.releaseEventId);map("PATH_SEGMENTS",r.pathSegmentId);
    };
    auto &m=renamed.model;
    if(m.availableResources){
        for(auto &r:*m.availableResources)resource(r);
        sort(*m.availableResources);
    }
    for(auto &a:m.tasks){
        map("activity",a.id);map("activity",a.parentId);map("activity",a.templateInstanceId);
        map("PROCESSES",a.processTemplateId);map("WORK_STEPS",a.workTemplateStepId);map("ROUTES",a.routeTemplateId);
        map("RESOURCES",a.previousCrewId);map("RESOURCES",a.execution.actualCrewId);
        rekey("RESOURCES",a.execution.actualOccupancy);rekey("RESOURCES",a.execution.actualDemand);
        for(auto &q:a.requirements){map("RESOURCES",q.resourceId);map("activity",q.releaseEventId);}
        std::sort(a.requirements.begin(),a.requirements.end(),[](auto &x,auto &y){return x.resourceId<y.resourceId;});
        for(auto &r:a.resources)resource(r);
        sort(a.resources);
    }
    sort(m.tasks);
    for(auto &d:m.dependencies){
        map("activity",d.predecessor);map("activity",d.successor);
        map("PROCESS_LINKS",d.templateRelationId);map("STEP_LINKS",d.workTemplateStepRelationId);
    }
    std::sort(m.dependencies.begin(),m.dependencies.end(),[](auto &x,auto &y){
        return std::tie(x.predecessor,x.successor)<std::tie(y.predecessor,y.successor);
    });
    for(auto rules:{&m.site.spaceRequirements,&m.site.spaceChanges})
        for(auto &r:*rules){map("activity",r.taskId);map("RESOURCES",r.spaceId);}
    for(auto &r:m.site.materials)map("MATERIALS",r.id);
    sort(m.site.materials);
    for(auto &r:m.site.stock){map("MATERIALS",r.materialId);map("activity",r.taskId);}
    auto &c=renamed.catalog;
    auto catalog=[&](QString group,auto &values){
        rekey(group,values);
        for(auto &v:values)map(group,v.id);
    };
    catalog("PROCESSES",c.processes);rekey("PROCESSES",c.standards);
    catalog("WORK_STEPS",c.steps);catalog("PROCESS_LINKS",c.processLinks);catalog("STEP_LINKS",c.stepLinks);
    catalog("PATH_NODES",c.nodes);catalog("PATH_SEGMENTS",c.segments);
    catalog("ROUTES",c.routes);catalog("ROUTE_STEPS",c.routeSteps);
    for(auto &step:c.steps)map("PROCESSES",step.templateId);
    for(auto &link:c.processLinks){map("PROCESSES",link.predecessor);map("PROCESSES",link.successor);}
    for(auto &link:c.stepLinks){map("WORK_STEPS",link.predecessor);map("WORK_STEPS",link.successor);}
    for(auto &seg:c.segments){
        map("PATH_NODES",seg.fromNodeId);map("PATH_NODES",seg.toNodeId);map("RESOURCES",seg.resourceId);
        map("activity",seg.activationEventId);map("activity",seg.deactivationEventId);
    }
    for(auto &route:c.routes)map("ROUTES",route.alternativeRouteId);
    for(auto &step:c.routeSteps){map("ROUTES",step.routeId);map("PATH_SEGMENTS",step.segmentId);}
    auto exceptions=c.exceptions;c.exceptions.clear();
    for(auto key:exceptions.keys()){
        auto value=exceptions[key];map("RESOURCES",key.first);c.exceptions[key]=value;
    }
    sameInput(original,renamed);
    QCOMPARE(encode(original),encode(renamed));
}
}
class TextTests:public QObject {
    Q_OBJECT
private slots:
    void actualMethodLocation(){
        for(bool occupancy:{false,true}){
            auto raw=sample("07-task-modes").replace("\r\n","\n").trimmed()+"\n\n[ACTUALS]\nT1 status=in_progress start=2026-12-07T08:00 remaining_minutes=10";
            raw+=occupancy?"\n\n[ACTUAL_OCCUPANCY]\nT1 E1":"\n\n[ACTUAL_WORK]\nT1";
            raw+=" start=2026-12-07T08:00 finish=2026-12-07T08:05\n";
            auto p=parse(raw);
            QVERIFY(!p.input);
            const auto error=p.diagnostics.first();
            QCOMPARE(error.at.section,QString("ACTUALS"));QCOMPARE(error.at.line,33);
            QVERIFY(error.message.contains("actual_method"));
            raw.replace("remaining_minutes=10","remaining_minutes=10 actual_method=XM1");
            auto locked=raw;
            p=parse(locked.replace("policy=auto","policy=locked method=XM2"));
            QVERIFY(!p.input);QCOMPARE(p.diagnostics.first().at.line,33);
            QVERIFY(p.diagnostics.first().at.column>1);
            auto bad=raw;
            p=parse(bad.replace("08:05","08:00"));
            QVERIFY(!p.input);QCOMPARE(p.diagnostics.first().at.line,36);
            raw.replace("[PROJECT]\n","[PROJECT]\ndata_date=2026-12-08\n");
            p=parse(raw);QVERIFY2(p.input,qPrintable(p.diagnostics.value(0).message));
            auto result=solve(*p.input);
            QCOMPARE(result.methods.value(1),1);QCOMPARE(result.remainingMinutes.value(1),10);
        }
    }
    void independentModeProof(){
        for(bool actual:{false,true}){
            auto input=parse(sample("07-task-modes")).input.value();
            auto &a=input.model.tasks[0];
            a.methods[1].requirements[0].demand=2;
            if(actual){
                a.actualMethod=1;
                a.execution.status=ExecutionStatus::InProgress;
                a.execution.actualStart=input.model.projectStart;
                a.execution.remainingDurationMinutes=30;
                input.options.statusDate=input.model.projectStart.date().addDays(1);
            }else a.selection={ModePolicy::Locked,1};
            auto &other=input.model.tasks[1];
            other.requirements.clear();
            other.methods[3].name="A";other.methods[4].name="B";
            for(int limit:{1,32}){
                input.options.maxCandidates=limit;
                auto r=solve(input);
                QCOMPARE(r.status,ScheduleStatus::Infeasible);
                QCOMPARE(r.termination,limit==1?"candidate_limit":"task_capacity_gap");
                QVERIFY(r.impossible.contains(a.id));
                QVERIFY(!r.conflicts.value(a.id).isEmpty());
                QVERIFY(!r.publishable());
                QVERIFY(r.verified>0);
                QCOMPARE(r.search.valid,0);
                QVERIFY_THROWS_EXCEPTION(std::invalid_argument,resultFile(r,"fixed"));
            }
        }
    }
    void methodSearch(){
        auto raw=sample("07-task-modes");
        auto input=parse(raw).input.value();
        auto &a=input.model.tasks[0];
        a.selection={ModePolicy::Prefer,1};
        QCOMPARE(solve(input).methods.value(1),2);
        a.methods[1].requirements.clear();
        QCOMPARE(solve(input).methods.value(1),1);
        input=parse(raw).input.value();
        input.model.tasks[0].methods[1].requirements[0].demand=2;
        auto r=solve(input);
        QVERIFY(r.isComplete());QCOMPARE(r.methods.value(1),2);
        input.options.maxCandidates=1;
        r=solve(input);
        QCOMPARE(r.termination,QString("candidate_limit"));QCOMPARE(r.status,ScheduleStatus::Partial);
        QVERIFY(!r.methods.contains(1));
        input.options.maxCandidates=32;
        input.model.tasks[0].selection={ModePolicy::Locked,1};
        r=solve(input);QCOMPARE(r.status,ScheduleStatus::Infeasible);
        input.model.tasks[0].selection={};
        input.model.tasks[0].methods[2].requirements[0].demand=2;
        r=solve(input);QCOMPARE(r.termination,QString("task_capacity_gap"));
        for(auto goal:{OptimizationGoal::Stable,OptimizationGoal::Continuity}){
            input=parse(raw).input.value();input.options.optimizationGoal=goal;
            QCOMPARE(solve(input).methods.value(1),2);
        }
    }
    void methodProduction(){
        auto raw=header+R"([RESOURCES]
C1 type=crew name="slow" skills=A
C2 type=crew name="fast" skills=B
[TASKS]
T1 name="wall" mode=quantity trade=A quantity=80 unit=m2 productivity=10
[EXECUTION_MODES]
XM1 task=T1 name="slow"
XM2 task=T1 name="fast" trade=B productivity=20
)";
        auto p=parse(raw);QVERIFY(p.input);
        auto r=solve(*p.input);QCOMPARE(r.methods.value(1),2);
        QCOMPARE(r.crewAssignments.value(1),2);QCOMPARE(r.remainingMinutes.value(1),240);
        p.input->model.availableResources->last().availableFrom=QDate(2026,10,5);
        r=solve(*p.input);QCOMPARE(r.methods.value(1),1);QCOMPARE(r.remainingMinutes.value(1),480);
        auto facts=raw+"[ACTUALS]\nT1 status=in_progress start=2026-10-01T08:00 completed=30 crew=C1";
        facts.replace("[PROJECT]\n","[PROJECT]\ndata_date=2026-10-02\n");
        QVERIFY(!parse(facts).input);
        facts+=" actual_method=XM1";
        p=parse(facts);QVERIFY(p.input);
        r=solve(*p.input);QCOMPARE(r.methods.value(1),1);QCOMPARE(r.remainingMinutes.value(1),300);
        p=parse(facts+" remaining_minutes=120");QVERIFY(p.input);
        r=solve(*p.input);QCOMPARE(r.remainingMinutes.value(1),120);
        auto paused=facts;paused.replace("in_progress","suspended");
        p=parse(paused+" resume=2026-10-05T08:00");QVERIFY(p.input);
        QCOMPARE(solve(*p.input).methods.value(1),1);
        facts.replace("in_progress","completed");facts.replace("completed=30","completed=80");
        p=parse(facts+" finish=2026-10-01T17:00");QVERIFY(p.input);
        r=solve(*p.input);QVERIFY(r.forecast.isEmpty());QVERIFY(r.methods.isEmpty());QCOMPARE(r.actualMethods.value(1),1);
    }
    void methodSharedSite(){
        auto raw=sample("07-task-modes")+R"(
[RESOURCES]
S3 type=workface name="zone" capacity=2
E4 type=equipment name="stage" capacity=1
E5 type=equipment name="hold" capacity=1
[EVENTS]
EV4 name="release" status=planned time=2026-12-07T16:00
[REQUIREMENTS]
T1 E5 occupancy=until_release release=EV4
T1 S3
T2 S3
T2 E4 occupancy=start phase_minutes=30
[MATERIALS]
M1 name="stock" unit=t opening=2 opening_at=2026-12-07T08:00
[MATERIAL_DEMANDS]
T1 M1 quantity=1 unit=t
T2 M1 quantity=1 unit=t
[EXECUTION_MODES]
XM3 task=T2 name="slow" duration=9h
XM4 task=T2 name="normal"
[TASKS]
T3 name="done" duration=1h crew_required=false
[DEPENDENCIES]
T2 -> T3
)";
        auto p=parse(raw);QVERIFY(p.input);
        auto r=solve(*p.input);
        QVERIFY(r.isComplete());QCOMPARE(r.combinations,4);QCOMPARE(r.methods.value(1),2);
        QCOMPARE(r.methods.value(2),4);QCOMPARE(r.reservations[1][1],1.);
        QCOMPARE(r.reservations[2][1],1.);QCOMPARE(r.usage[4].loadHours,0.5);
        QVERIFY(r.forecast[3].start>=r.forecast[2].finish);
        QCOMPARE(r.occupancy[1][5].last().finish,r.dates[4].finish);
    }
    void methodBudget(){
        auto input=parse(header).input.value();
        for(int i=1;i<=20;++i){
            Activity a;a.id=i;a.name=QString::number(i);a.durationMinutes=30;
            for(int j=1;j<=3;++j)a.methods[i*3+j].name=QString::number(j);
            input.model.tasks.append(a);
        }
        for(int limit:{1,32}){
            input.options.maxCandidates=limit;
            const auto r=solve(input);
            QCOMPARE(r.candidates,limit);QCOMPARE(r.combinations,limit);
            QCOMPARE(r.termination,QString("candidate_limit"));
            QCOMPARE(r.methods,solve(input).methods);
        }
        std::atomic_bool cancel=true;input.options.cancelRequested=&cancel;
        QCOMPARE(solve(input).status,ScheduleStatus::Cancelled);
        cancel=false;input.options.timeoutMs=1;
        input.options.progress=[](const char *,int,int){QThread::msleep(5);};
        QCOMPARE(solve(input).termination,QString("timeout"));
    }
    void canonicalFixtureSensitivity(){
        auto input=parse(sample("07-task-modes")).input.value();
        input.model.dependencies.append({1,2});
        const auto original=encode(input);
        input.model.dependencies.first().lagDays=1;
        QVERIFY(encode(input)!=original);
        input.model.dependencies.first().lagDays=0;
        QCOMPARE(encode(input),original);
        input.model.availableResources->first().dailyCapacity[input.model.projectStart.date()]=2;
        QVERIFY(encode(input)!=original);
    }
    void truncationRoundTrip(){
        for(bool modes:{false,true}){
            auto raw=modes?sample("07-task-modes"):sample("levels/L4.2-material-inventory-supply");
            if(modes)raw.replace("XM1 E1 demand=1","XM1 E1 demand=2");
            else raw.replace("quantity=8 unit=t source=EV3","quantity=1 unit=t source=EV3");
            auto input=parse(raw).input.value();
            if(modes){
                input.options.maxCandidates=1;
                input.options.historyBytes=0;
            }else input.options.historyEntries=0;
            auto r=solve(input);
            QCOMPARE(r.status,ScheduleStatus::Partial);
            QVERIFY(r.search.droppedConflicts>0);
            auto loaded=readResult(resultFile(r,"history"),input,"history");
            QCOMPARE(loaded.search.droppedConflicts,r.search.droppedConflicts);
            QCOMPARE(loaded.conflicts,r.conflicts);
            QCOMPARE(loaded.dates,r.dates);
            const auto doc=report(input,r);
            QCOMPARE(report(input,loaded),doc);
            QCOMPARE(doc["search"]["dropped_conflicts"].toInteger(),r.search.droppedConflicts);
            if(modes){
                QCOMPARE(doc["tasks"][0]["method_alternatives"][1]["state"].toString(),"untried");
                r.attemptedMethods.clear();
                auto missing=readResult(resultFile(r,"missing"),input,"missing");
                QCOMPARE(report(input,missing)["tasks"][0]["method_alternatives"][1]["state"].toString(),"unrecorded");
            }
        }
    }
    void legacySchedules(){
        for(QString name:{"minimal","07-task-modes"}){
            QFile f(QString(EXAMPLES_DIR)+"../tests/fixtures/results/"+name+".b64");
            QVERIFY(f.open(QIODevice::ReadOnly));
            auto old=decodeSchedule(QByteArray::fromBase64(f.readAll()));
            QVERIFY(!old.search.historyKnown);
            auto input=parse(sample(name)).input.value();
            auto current=solve(input);
            QCOMPARE(current.dates,old.dates);
            QCOMPARE(current.methods,old.methods);
            QCOMPARE(current.causes,old.causes);
            auto restored=readResult(resultFile(old,"legacy"),input,"legacy");
            QVERIFY(report(input,restored).value("search")["dropped_conflicts"].isNull());
            QVERIFY(!report(input,current)["search"].toObject().contains("dropped_conflicts"));
        }
    }
    void methodRoundTrip(){
        auto raw=sample("07-task-modes");
        auto input=parse(raw).input.value();
        auto canonical=encode(input);QVERIFY(parse(canonical).input);
        QCOMPARE(encode(*parse(canonical).input),canonical);
        auto r=solve(input);
        auto data=resultFile(r,"test");auto loaded=readResult(data,input,"test");
        QCOMPARE(loaded.methods,r.methods);QCOMPARE(loaded.attemptedMethods,r.attemptedMethods);
        input.model.tasks[0].methods[1].duration=130;
        QVERIFY(fingerprint(input)!=r.inputDigest);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,readResult(data,input,"test"));
        for(auto extra:{"[EXECUTION_MODES]\nXM1 task=T1 name=\"bad\"","[MODE_SELECTION]\nT2 policy=auto",
            "[MODE_REQUIREMENTS]\nXM1 E1","[EXECUTION_MODES]\nXM3 task=T1 name=\"bad\" productivity=4"}){
            auto p=parse(raw+extra);QVERIFY(!p.input);QVERIFY(!p.diagnostics.isEmpty());
            QVERIFY(p.diagnostics.first().at.line>0);
        }
    }
    void executionModes(){
        auto raw=sample("07-task-modes");
        auto p=parse(raw);
        QVERIFY(p.input);
        auto r=solve(*p.input);
        QVERIFY(r.isComplete());
        QCOMPARE(r.methods.value(1),2);
        QCOMPARE(r.forecast[1].start,p.input->model.projectStart);
        QCOMPARE(r.forecast[1].finish.time(),QTime(15,0));
        QCOMPARE(r.forecast[2].start,p.input->model.projectStart);
        QCOMPARE(r.objectives.finish,p.input->model.projectStart.addSecs(9*3600));
        for(int i:{0,1,2}){
            auto fake=r;
            if(i==0)fake.methods[1]=1;
            if(i==1)fake.occupancy[1].clear();
            if(i==2)fake.methods[2]=2;
            SchedulingEngine::validate(p.input->model,p.input->options,fake);
            QVERIFY(!fake.publishable());
        }
        p=parse(raw.replace("policy=auto","policy=locked method=XM1"));
        QVERIFY(p.input);
        r=solve(*p.input);
        QCOMPARE(r.methods.value(1),1);
        QCOMPARE(r.objectives.finish,p.input->model.projectStart.addDays(1).addSecs(7200));
        QCOMPARE(r.usage[1].loadHours,10.);
        QVERIFY(!r.occupancy[1].contains(2));
    }
    void undoSiteCondition(){
        ProjectDocument doc;
        QVERIFY(doc.open(QString(EXAMPLES_DIR)+"04-site-constraints.pfl").empty());
        auto withHistory=doc.bytes()+"[ACTUALS]\nT1 status=in_progress start=2026-12-07T08:00 remaining_minutes=60\n"
            "[ACTUAL_CONSUMPTION]\nT1 M1 quantity=1 unit=件 time=2026-12-07T09:00\n";
        QVERIFY(doc.replaceText(doc.revision(),withHistory).empty());
        const auto before=doc.bytes();
        for(auto r:doc.records())if(r.at.section=="SPACE_CONDITIONS"){
            QVERIFY(doc.applyChanges(doc.revision(),{{r,{}}}).empty());
            break;
        }
        auto after=doc.bytes();QVERIFY(after!=before);
        QVERIFY(after.contains("EV3 S3 handed_over=true"));
        QVERIFY(after.contains("T1 S3 occupancy=full"));
        for(auto r:doc.records())if(r.at.section=="MATERIAL_DEMANDS"){
            QVERIFY(doc.applyChanges(doc.revision(),{{r,{}}}).empty());
            break;
        }
        const auto released=doc.bytes();
        QVERIFY(released!=after);
        QVERIFY(released.contains("T1 M1 quantity=1 unit=件 time="));
        QVERIFY(released.contains("T1 status=in_progress"));
        QVERIFY(released.contains("T1 -> T2"));
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),after);
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),before);
        QVERIFY(doc.redo());QCOMPARE(doc.bytes(),after);
        QVERIFY(doc.redo());QCOMPARE(doc.bytes(),released);
    }
    void renamedFaceSupplement(){
        QTemporaryDir dir;ProjectDocument doc;auto file=dir.filePath("faces.pfl");
        const QByteArray source="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"楼层\" crew_required=false\n[RESOURCES]\nS1 type=workface name=\"东\"\nS2 type=workface name=\"西\"\n";
        QVERIFY(ProjectDocument::writeNewFile(file,source).empty());QVERIFY(doc.open(file).empty());
        QVERIFY(doc.split(1,{{1,120}}).empty());
        auto first=doc.snapshot()->model.tasks[1];first.name="单独名称";
        QVERIFY(doc.editTask(first,{1}).empty());
        QVERIFY(doc.split(1,{{1,240},{2,360}}).empty());
        const auto input=doc.snapshot();
        QCOMPARE(input->model.tasks.size(),3);QCOMPARE(input->model.tasks[1].durationMinutes,120);
        QCOMPARE(input->model.tasks[1].name,"单独名称");QVERIFY(input->model.dependencies.empty());
        auto revision=doc.revision();QVERIFY(doc.split(1,{{1,240},{2,360}}).empty());QCOMPARE(doc.revision(),revision);
    }
    void incomingRefinement(){
        for(bool serial:{true,false}){
            QTemporaryDir dir;ProjectDocument doc;auto file=dir.filePath("entry.pfl");
            const QByteArray source="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
                "T1 name=\"施工\" crew_required=false\nT2 name=\"前驱\" crew_required=false\n"
                "[DEPENDENCIES]\nT2 -> T1 lag_days=1 calendar=workday category=legal source=manual\n";
            QVERIFY(ProjectDocument::writeNewFile(file,source).empty());QVERIFY(doc.open(file).empty());
            auto preview=doc;
            QVERIFY(preview.refine(1,{{"甲",240},{"乙",240}},serial).empty());
            QCOMPARE(doc.bytes(),source);QVERIFY(!doc.undo());
            QVERIFY(doc.commitPreview(std::move(preview)));auto edited=doc.bytes();
            QVERIFY(doc.undo());QCOMPARE(doc.bytes(),source);QVERIFY(doc.redo());
            QVERIFY(doc.save().empty());QVERIFY(doc.open(file).empty());QCOMPARE(doc.bytes(),edited);
            auto input=doc.snapshot();QSet<int> targets;
            for(auto d:input->model.dependencies)if(d.predecessor==2){
                targets<<d.successor;QCOMPARE(d.category,"legal");QCOMPARE(d.sourceType,"manual");
                QCOMPARE(d.calendar,LagCalendar::Workday);QCOMPARE(d.lagDays,1.);
            }
            QCOMPARE(targets,(serial?QSet<int>{3}:QSet<int>{3,4}));
        }
    }
    void protectedRefinement_data(){
        QTest::addColumn<QByteArray>("extra");
        QTest::addColumn<QString>("reference");
        QTest::newRow("actual")<<QByteArray("[ACTUALS]\nT1 status=completed start=2026-12-07T08:00 finish=2026-12-07T09:00\n")<<QString("ACTUALS");
        QTest::newRow("baseline")<<QByteArray("[PREVIOUS_PLAN]\nT1 start=2026-12-07T08:00 finish=2026-12-07T09:00\n")<<QString("PREVIOUS_PLAN");
        QTest::newRow("material")<<QByteArray("[MATERIALS]\nM1 name=\"料\" unit=t opening=2 opening_at=2026-12-07T08:00\n[MATERIAL_DEMANDS]\nT1 M1 quantity=1 unit=t\n")<<QString("MATERIAL_DEMANDS");
        QTest::newRow("release")<<QByteArray("[EVENTS]\nEV3 name=\"释放\" status=planned time=2026-12-08T08:00\n[RESOURCES]\nE1 type=equipment name=\"车\"\n[REQUIREMENTS]\nT1 E1 occupancy=until_release release=EV3\n")<<QString("EV3");
        QTest::newRow("template")<<QByteArray("[PROCESSES]\n1 name=\"工序\"\n")<<QString("PROCESSES");
        QTest::newRow("derived")<<QByteArray("[DEPENDENCIES]\nT1 -> T2 source=process_template\n")<<QString("process_template");
    }
    void protectedRefinement(){
        QFETCH(QByteArray,extra);QFETCH(QString,reference);
        QTemporaryDir dir;ProjectDocument doc;auto file=dir.filePath("B09.pfl");
        QByteArray source="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\ndata_date=2026-12-08\n"
            "[TASKS]\nT1 name=\"施工\" crew_required=false\nT2 name=\"检查\" crew_required=false\n";
        if(reference=="PROCESSES")source.replace("T1 name","T1 process=1 name");
        source+=extra;
        QVERIFY(ProjectDocument::writeNewFile(file,source).empty());QVERIFY(doc.open(file).empty());
        for(auto line:{"# before\n","# after\n"})QVERIFY(doc.replaceText(doc.revision(),doc.bytes()+line).empty());
        QVERIFY(doc.undo());auto before=doc.bytes();auto revision=doc.revision();
        auto errors=doc.refine(1,{{"甲",120},{"乙",360}},false);
        QVERIFY(!errors.empty());QVERIFY2(errors.first().message.contains(reference),qPrintable(errors.first().message));
        QCOMPARE(doc.bytes(),before);QCOMPARE(doc.revision(),revision);
        QVERIFY(doc.redo());QCOMPARE(doc.bytes(),before+"# after\n");
        QVERIFY(doc.undo());QVERIFY(doc.undo());QCOMPARE(doc.bytes(),source);
    }
    void mixedHistoryRemoval(){
        const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\ndata_date=2026-12-08\n"
            "[TASKS]\nT1 name=\"安装\" crew_required=false\nT2 name=\"准备\" crew_required=false\n"
            "[RESOURCES]\nE1 type=equipment name=\"车\"\n[REQUIREMENTS]\nT1 E1\nT2 E1\n"
            "[ACTUALS]\nT2 status=completed start=2026-12-07T08:00 finish=2026-12-07T09:00\n"
            "[ACTUAL_OCCUPANCY]\nT2 E1 start=2026-12-07T08:00 finish=2026-12-07T09:00\n";
        QTemporaryDir dir;ProjectDocument doc;auto file=dir.filePath("mixed.pfl");
        QVERIFY(ProjectDocument::writeNewFile(file,base).empty());QVERIFY(doc.open(file).empty());
        auto revision=doc.revision();
        QVector<ProjectDocument::Change> changes;
        for(const auto &r:doc.records())if(r.at.section=="REQUIREMENTS")changes.append(ProjectDocument::Change{r,{}});
        auto errors=doc.applyChanges(revision,changes);
        QVERIFY(!errors.empty());QVERIFY(errors.first().message.contains("T2 E1") && errors.first().message.contains("ACTUAL_OCCUPANCY"));
        QVERIFY(!doc.editTask(doc.snapshot()->model.tasks[1],{}).empty());
        QCOMPARE(doc.bytes(),base);QCOMPARE(doc.revision(),revision);QVERIFY(!doc.undo());
    }
    void bindingParity_data(){
        QTest::addColumn<bool>("flow");
        QTest::addColumn<bool>("batch");
        for(bool flow:{false,true})for(bool batch:{false,true})
            QTest::newRow(flow?(batch?"flow-batch":"flow-form"):(batch?"ordinary-batch":"ordinary-form"))<<flow<<batch;
    }
    void bindingParity(){
        QFETCH(bool,flow);QFETCH(bool,batch);
        QTemporaryDir dir;ProjectDocument doc;
        const auto path=dir.filePath("binding.pfl");
        const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"施工\" duration=8h crew_required=false\n[RESOURCES]\nE1 name=\"吊车\" type=equipment\nS2 name=\"东\" type=workface\n";
        QVERIFY(ProjectDocument::writeNewFile(path,base).empty());QVERIFY(doc.open(path).empty());
        QVERIFY(doc.refine(1,{{"甲",240},{"乙",240}},true).empty());
        QByteArray source=doc.bytes()+"[REQUIREMENTS]\nT2 E1 occupancy=start phase_minutes=10\nT2 S2\nT3 S2\n";
        if(flow)source.replace("source=manual","source=workface_flow");
        QVERIFY(doc.replaceText(doc.revision(),source).empty());
        auto rev=doc.revision();
        QVector<ProjectDocument::Change> changes;
        for(auto r:doc.records())if(r.at.section=="REQUIREMENTS" && r.at.entity=="T2" && r.fields["@resource"].value=="S2")
            changes.append(ProjectDocument::Change{r,{}});
        if(flow){
            auto renamed=doc;
            QVERIFY(renamed.renameSymbol(rev,{"RESOURCES","S2"},"S8").empty());
            QVERIFY(renamed.bytes().contains("T2 S8") && renamed.bytes().contains("T3 S8"));
            QVERIFY(renamed.undo());QCOMPARE(renamed.bytes(),source);
        }
        auto errors=batch?doc.applyChanges(rev,changes):doc.editTask(doc.snapshot()->model.tasks[1],{1});
        if(flow){
            QVERIFY(!errors.empty());QVERIFY(errors.first().message.contains("T2") && errors.first().message.contains("S2"));
            QCOMPARE(doc.revision(),rev);QCOMPARE(doc.bytes(),source);
        }else{
            QVERIFY2(errors.empty(),errors.empty()?"":qPrintable(errors.first().message));
            QCOMPARE(doc.bytes(),QByteArray(source).replace("T2 S2\n","\n"));
            QVERIFY(doc.undo());QCOMPARE(doc.bytes(),source);QVERIFY(doc.redo());
            QVERIFY(doc.save().empty());QVERIFY(doc.open(path).empty());
            QCOMPARE(doc.snapshot()->model.tasks[1].requirements.size(),1);
        }
    }
    void inferredLastBinding(){
        const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\npool=inferred\n"
            "[TASKS]\nT1 name=\"施工\" crew_required=false\n[RESOURCES]\nS2 type=workface name=\"东\"\n[REQUIREMENTS]\nT1 S2\n";
        QTemporaryDir dir;ProjectDocument doc;auto file=dir.filePath("pool.pfl");
        QVERIFY(ProjectDocument::writeNewFile(file,base).empty());QVERIFY(doc.open(file).empty());
        auto rev=doc.revision();
        for(bool batch:{true,false}){
            auto errors=batch?doc.applyChanges(rev,{{doc.records().last(),{}}}):doc.editTask(doc.snapshot()->model.tasks.first(),{});
            QVERIFY(!errors.empty());QVERIFY(errors.first().message.contains("推导资源池"));
            QCOMPARE(doc.revision(),rev);QCOMPARE(doc.bytes(),base);QCOMPARE(doc.undoDepth(),0);
        }
    }
    void ordinarySummaryRename(){
        QTemporaryDir dir;ProjectDocument doc;auto path=dir.filePath("summary.pfl");
        const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"施工\" duration=8h crew_required=false\n";
        QVERIFY(ProjectDocument::writeNewFile(path,base).empty());QVERIFY(doc.open(path).empty());
        QVERIFY(doc.refine(1,{{"施工",120},{"施工",360}},false).empty());
        auto parent=doc.snapshot()->model.tasks.first();parent.name="新名称";parent.notes="仅汇总";
        QVERIFY(doc.editTask(parent,{}).empty());QVERIFY(doc.save().empty());QVERIFY(doc.open(path).empty());
        const auto tasks=doc.snapshot()->model.tasks;
        QCOMPARE(tasks[1].name,"施工");QVERIFY(tasks[2].notes.isEmpty());
        QCOMPARE(tasks[1].durationMinutes,120);QCOMPARE(tasks[2].durationMinutes,360);
    }
    void refineBindings(){
        QTemporaryDir dir;ProjectDocument doc;
        auto path=dir.filePath("assigned.pfl");
        const QByteArray source="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"施工\" duration=8h crew_required=false\nT2 name=\"准备\" crew_required=false\n"
            "[DEPENDENCIES]\nT2 -> T1 lag_days=1 calendar=workday category=legal source=manual\n"
            "[RESOURCES]\nE1 type=equipment name=\"设备\"\n[REQUIREMENTS]\nT1 E1 demand=2 occupancy=full\n";
        QVERIFY(ProjectDocument::writeNewFile(path,source).empty());QVERIFY(doc.open(path).empty());
        QVERIFY(!doc.refine(1,{{"甲",240},{"乙",240}},false).empty());
        QCOMPARE(doc.bytes(),source);
        QVERIFY(doc.refine(1,{{"甲",240,{"E1"}},{"乙",240}},false).empty());
        QVERIFY(doc.save().empty());QVERIFY(doc.open(path).empty());
        auto input=doc.snapshot();
        QCOMPARE(input->model.dependencies.size(),2);
        for(const auto &d:input->model.dependencies){
            QCOMPARE(d.predecessor,2);QCOMPARE(d.lagDays,1);QCOMPARE(d.category,"legal");
            QCOMPARE(d.sourceType,"manual");
        }
        QCOMPARE(doc.bytes().count("calendar=workday"),2);
        QCOMPARE(doc.bytes().count("occupancy=full"),1);
        QCOMPARE(input->model.tasks[2].requirements.first().demand,2);
        QVERIFY(input->model.tasks[0].requirements.empty());QVERIFY(input->model.tasks[3].requirements.empty());
    }
    void ordinaryRefinement(){
        QTemporaryDir dir;ProjectDocument doc;
        auto path=dir.filePath("refine.pfl");
        const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"施工\" duration=8h crew_required=false\nT2 name=\"验收\" crew_required=false\n[DEPENDENCIES]\nT1 -> T2 source=manual\n";
        QVERIFY(ProjectDocument::writeNewFile(path,base).empty());QVERIFY(doc.open(path).empty());
        for(bool serial:{false,true}){
            QVERIFY(doc.refine(1,{{"甲",240},{"乙",240}},serial).empty());
            auto input=doc.snapshot();QCOMPARE(input->model.dependencies.size(),2);
            for(auto d:input->model.dependencies)QVERIFY(d.predecessor!=1 && d.successor!=1);
            QVERIFY(doc.undo());QCOMPARE(doc.bytes(),base);QVERIFY(doc.redo());QVERIFY(doc.undo());
        }
        QVERIFY(doc.replaceText(doc.revision(),base+"[ACTUALS]\nT1 status=not_started\n").empty());
        auto rev=doc.revision();auto before=doc.bytes();
        QVERIFY(!doc.refine(1,{{"甲",240},{"乙",240}},true).empty());
        QCOMPARE(doc.revision(),rev);QCOMPARE(doc.bytes(),before);QVERIFY(doc.undo());QCOMPARE(doc.bytes(),base);
    }
    void progressiveSplit(){
        QTemporaryDir dir;
        ProjectDocument doc;
        auto path=dir.filePath("split.pfl");
        const QByteArray original="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"施工\" crew_required=false\nT2 name=\"施工\" parent=T1\n"
            "T3 name=\"施工\" parent=T1 crew_required=false independent_crew=true\n";
        QVERIFY(ProjectDocument::writeNewFile(path,original).empty());QVERIFY(doc.open(path).empty());
        auto parent=doc.snapshot()->model.tasks.first();
        parent.trade="安装工";
        QVERIFY(doc.editTask(parent,{},true).empty());
        auto edited=doc.snapshot();
        QCOMPARE(edited->model.tasks[1].trade,"安装工");
        QVERIFY(edited->model.tasks[1].needsSharedCrew());
        QVERIFY(!edited->model.tasks[2].crewRequired && edited->model.tasks[2].independentCrew);
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),original);
        parent.setCrewPolicy(Activity::CrewPolicy::Shared);
        QVERIFY(doc.editTask(parent,{},false,false,false,{},true).empty());
        QCOMPARE(doc.bytes().count("independent_crew=false"),2);
        QCOMPARE(doc.bytes().count("crew_required=true"),3);
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),original);
        const auto quantity=original+"T4 name=\"施工\" parent=T1 mode=quantity quantity=8 unit=t productivity=2\n";
        QVERIFY(doc.replaceText(doc.revision(),quantity).empty());
        parent.setCrewPolicy(Activity::CrewPolicy::Independent);
        const auto rev=doc.revision();
        auto errors=doc.editTask(parent,{},false,false,false,{},true);
        QVERIFY(!errors.empty());QCOMPARE(doc.revision(),rev);QCOMPARE(doc.bytes(),quantity);
        QVERIFY(errors.first().at.entity=="T4" || errors.first().message.contains("T4"));
    }
    void progressiveEdits(){
        QTemporaryDir dir;
        ProjectDocument doc;
        const auto file=dir.filePath("tasks.pfl");
        QVERIFY(ProjectDocument::writeNewFile(file,"[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n").empty());
        QVERIFY(doc.open(file).empty());
        for(int i=1;i<=3;++i)QVERIFY(doc.addTask(i,QString::number(i)).empty());
        QVERIFY(!doc.snapshot()->model.tasks.first().needsSharedCrew());
        auto before=doc.bytes();
        auto stale=doc;
        QVERIFY(stale.chainTasks(doc.revision(),{1,2}).empty());
        QVERIFY(doc.replaceText(doc.revision(),before+"[RESOURCES]\nC1 type=crew name=\"木班\" skills=木工\n").empty());
        QVERIFY(!doc.commitPreview(std::move(stale)));
        QVERIFY(doc.undo());QVERIFY(doc.redo());
        const auto withCrew=doc.snapshot();
        for(const auto &task:withCrew->model.tasks)QVERIFY(!task.needsSharedCrew());
        QVERIFY(withCrew->model.dependencies.empty());
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),before);
        auto preview=doc;
        auto cycle=doc.chainTasks(doc.revision(),{1,2,3,1});
        QVERIFY(!cycle.empty());
        for(auto id:{"T1","T2","T3"})QVERIFY(cycle.first().message.contains(id));
        QCOMPARE(doc.bytes(),before);QCOMPARE(doc.revision(),preview.revision());
        QVERIFY(preview.chainTasks(doc.revision(),{1,2,3}).empty());
        QCOMPARE(doc.bytes(),before);
        QVERIFY(doc.commitPreview(std::move(preview)));
        auto rev=doc.revision();auto linked=doc.bytes();
        QVERIFY(doc.chainTasks(rev,{1,2,3}).empty());
        QVERIFY(!doc.chainTasks(rev,{3,1}).empty());
        QCOMPARE(doc.revision(),rev);QCOMPARE(doc.bytes(),linked);
        QVERIFY(doc.replaceText(rev,linked+"[CALENDAR_EXCEPTIONS]\n2026-12-08 working=false\n").empty());
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),linked);
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),before);
        QVERIFY(doc.redo());QCOMPARE(doc.bytes(),linked);
        QVERIFY(doc.undo());
        for(int i=0;i<3;++i){
            auto task=doc.snapshot()->model.tasks[i];
            task.crewRequired=i!=0;task.independentCrew=i==1;
            QVERIFY(doc.editTask(task,{}).empty());
        }
        QVERIFY(doc.replaceText(doc.revision(),doc.bytes()+"\n[TASKS]\nT4 name=\"旧\"\nT5 name=\"旧独立\" crew_required=false independent_crew=true\n").empty());
        const auto all=doc.snapshot()->model.tasks;
        for(auto task:all){
            task.name+="改";
            QVERIFY(doc.editTask(task,{}).empty());
        }
        QVERIFY(doc.save().empty());QVERIFY(doc.open(file).empty());
        auto normalized=parse(encode(*doc.snapshot()));QVERIFY(normalized.input);
        const auto &tasks=normalized.input->model.tasks;
        QCOMPARE(tasks.size(),5);
        for(int i=0;i<5;++i){
            QCOMPARE(tasks[i].crewRequired,i!=0 && i!=4);
            QCOMPARE(tasks[i].independentCrew,i==1 || i==4);
        }
        for(auto line:doc.bytes().split('\n'))if(line.startsWith("T4 "))QVERIFY(!line.contains("crew_required"));
    }
    void mergeBoundaries(){
        QByteArray a="a\nb\nc\nd\ne\n",l="A\nb\nc\nd\nE\n",r="A\nb\nC\nd\ne\n";
        QCOMPARE(*mergeLines(a,a,r),r);QCOMPARE(*mergeLines(a,l,a),l);QCOMPARE(*mergeLines(a,l,l),l);
        QCOMPARE(*mergeLines(a,l,r),"A\nb\nC\nd\nE\n");
        QCOMPARE(*mergeLines(a,"a\nx\nb\nc\nd\ne\n","a\nx\nb\nc\nd\nE\n"),"a\nx\nb\nc\nd\nE\n");
        QVERIFY(!mergeLines(a,"a\nx\nb\nc\nd\ne\n","a\ny\nb\nc\nd\ne\n"));
        QVERIFY(!mergeLines(a,"a\nd\ne\n","a\nb\ne\n"));
        QCOMPARE(*mergeLines(a,"a\nc\nd\ne\n","a\nb\nx\nc\nd\ne\n"),"a\nx\nc\nd\ne\n");
        QVERIFY(!mergeLines(a,"[TASKS]\nb\nc\nd\ne\n",r));
        QVERIFY(!mergeLines(a,QByteArray(8*1024*1024,'x'),r));
        QByteArray raw="\xef\xbb\xbf[TASKS]\r\n甲\n#\n#\n[TASKS]\r\n乙";
        QCOMPARE(*mergeLines(raw,QByteArray(raw).replace("甲","一"),QByteArray(raw).replace("乙","二")),
                 QByteArray(raw).replace("甲","一").replace("乙","二"));
        QTemporaryDir dir;
        auto file=dir.filePath("merge.pfl");
        auto base=sample("minimal"),external=QByteArray(base).replace("2h","4h"),local=QByteArray(base).replace("2h","3h");
        QVERIFY(ProjectDocument::writeNewFile(file,base).empty());
        ProjectDocument doc;QVERIFY(doc.open(file).empty());
        auto old=doc.revision();
        QVERIFY(doc.replaceText(old,local).empty());
        auto rev=doc.revision();
        QSaveFile f(file);QVERIFY(f.open(QIODevice::WriteOnly));f.write(external);QVERIFY(f.commit());
        QVERIFY(!doc.mergeExternal(old,external,external).empty());
        QVERIFY(!doc.mergeExternal(rev,base,base).empty());
        QCOMPARE(doc.savedBytes(),base);QCOMPARE(doc.bytes(),local);QCOMPARE(doc.revision(),rev);
        QVERIFY(doc.mergeExternal(rev,external,local).empty());
        QCOMPARE(doc.savedBytes(),external);QVERIFY(doc.dirty());QCOMPARE(doc.revision(),rev);
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),base);QCOMPARE(doc.savedBytes(),external);
        QVERIFY(doc.redo());QCOMPARE(doc.bytes(),local);
        QVERIFY(doc.mergeExternal(doc.revision(),external,external).empty());QVERIFY(!doc.dirty());
        QVERIFY(doc.undo());QVERIFY(doc.dirty());QVERIFY(!doc.changedOnDisk());
        QVERIFY(doc.redo());QVERIFY(!doc.dirty());
    }
    void catalogRename(){
        auto raw=QByteArray("\xef\xbb\xbf")+header+
            "[PROCESSES]\r\n01 name=\"工序 01\"\n2 name=\"二\"\n[PROCESS_LINKS]\n01 from=001 to=2\n"
            "[TASKS]\nT1 name=\"🌿施工 \\\"01\\\"\" process=01 crew_required=false # 01\r\n"
            "T10 name=\"十\" process=2 crew_required=false\n[RESOURCES]\nC1 name=\"班\" type=crew\nE2 name=\"机\" type=equipment\n"
            "[MATERIALS]\nM1 name=\"砂\" opening=0 opening_at=2026-10-01T08:00 unit=t\nM2 name=\"石\" opening=0 opening_at=2026-10-01T08:00 unit=t\n";
        QTemporaryDir dir;auto path=dir.filePath("catalog.pfl");
        QVERIFY(ProjectDocument::writeNewFile(path,raw).empty());
        ProjectDocument doc;QVERIFY(doc.open(path).empty());
        auto rev=doc.revision();
        QVERIFY(!doc.renameSymbol(rev,{"PROCESSES","1"},"2").empty());
        QVERIFY(!doc.renameSymbol(rev,{"RESOURCES","C1"},"C2").empty());
        QVERIFY(!doc.renameSymbol(rev,{"MATERIALS","M1"},"M2").empty());
        auto preview=doc;
        QVERIFY(preview.renameSymbol(rev,{"PROCESS_LINKS","1"},"9").empty());
        sameAfterRename(*doc.snapshot(),*preview.snapshot(),{"PROCESS_LINKS","1"},9);
        auto wrong=*preview.snapshot();
        QCOMPARE(wrong.model.dependencies.size(),1);
        wrong.model.dependencies.first().templateRelationId=8;
        QVERIFY(!sameExpandedEdges(*doc.snapshot(),wrong,"PROCESS_LINKS",1,9));
        wrong.model.dependencies.first().templateRelationId.reset();
        wrong.model.dependencies.first().workTemplateStepRelationId=9;
        QVERIFY(!sameExpandedEdges(*doc.snapshot(),wrong,"PROCESS_LINKS",1,9));
        QVERIFY(doc.renameSymbol(rev,{"PROCESSES","1"},"9").empty());
        QVERIFY(!doc.commitPreview(std::move(preview)));
        QCOMPARE(doc.bytes(),QByteArray(raw).replace("01 name","9 name").replace("from=001","from=9").replace("process=01","process=9"));
        QCOMPARE(doc.savedBytes(),raw);QVERIFY(!doc.changedOnDisk());
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),raw);
    }
    void chooseConflicts(){
        QByteArray base="a\nb\nc\nd\ne\nf\ng\n",local="A\nb\nC\nd\ne\nf\nG\n",remote="b\nX\nd\nE\nf\ng\n";
        int count=0;
        auto result=mergeLines(base,local,remote,[&](int line,QByteArray a,QByteArray b){
            ++count;
            return line==1?b:a;
        });
        QCOMPARE(count,2);
        QVERIFY(result);QCOMPARE(*result,"b\nC\nd\nE\nf\nG\n");
        QVERIFY(!mergeLines(base,local,remote,[](int,QByteArray,QByteArray){return std::optional<QByteArray>{};}));
    }
    void mergeAndRename(){
        QTemporaryDir dir;
        auto file=dir.filePath("合并 测试.pfl");
        auto base=QByteArray("\xef\xbb\xbf")+header+
            "[TASKS]\n  T1 name=\"T1 # 中文\" type=wait # T1\r\n[TASKS]\nT10 name=\"B\" type=wait\n"
            "[EVENTS]\nEV3 name=\"移交\"\n[DEPENDENCIES]\nT1 -> EV3\nEV3 -> T10\n";
        QVERIFY(ProjectDocument::writeNewFile(file,base).empty());
        ProjectDocument d;
        QVERIFY(d.open(file).empty());
        auto local=QByteArray(base).replace("中文","本地");
        auto remote=QByteArray(base).replace("\"B\"","\"外部\"");
        auto merged=mergeLines(base,local,remote);
        QVERIFY(merged);
        QCOMPARE(*merged,QByteArray(local).replace("\"B\"","\"外部\""));
        QVERIFY(!mergeLines(base,local,QByteArray(base).replace("中文","其他")));
        QVERIFY(!mergeLines(base,local,QByteArray(base).replace("中文\"","中文\" priority=2")));
        QVERIFY(!mergeLines(base,local,QByteArray(base).replace(base.split('\n')[5]+"\n","")));
        QVERIFY(d.replaceText(d.revision(),local).empty());
        QVERIFY(!d.mergeExternal(d.revision(),remote,*merged).empty());
        QCOMPARE(d.bytes(),local);
        QFile f(file);QVERIFY(f.open(QIODevice::WriteOnly));f.write(remote);f.close();
        QVERIFY(!d.save().empty());
        QVERIFY(!d.mergeExternal(d.revision(),remote,"bad").empty());
        QVERIFY(d.mergeExternal(d.revision(),remote,*merged).empty());
        QVERIFY(d.undo());QCOMPARE(d.bytes(),local);QVERIFY(!d.changedOnDisk());
        QVERIFY(d.redo());QVERIFY(d.save().empty());
        auto rev=d.revision();
        for(auto bad:{"T10","T3","T01","EV5","T2147483648"})
            QVERIFY(!d.renameSymbol(rev,{"TASKS","T1"},bad).empty());
        QVERIFY(d.renameSymbol(rev,{"TASKS","T1"},"T22").empty());
        QCOMPARE(d.bytes(),QByteArray(*merged).replace("T1 name","T22 name").replace("T1 ->","T22 ->"));
        QVERIFY(!d.renameSymbol(rev,{"TASKS","T22"},"T4").empty());
        QVERIFY(d.undo());QCOMPARE(d.bytes(),*merged);QVERIFY(d.redo());
    }
    void typedIndex(){
        Document rows;
        auto record=scanRecord(u"  C3 skills=\"工 种,安装\" name=\"EV3\" type=crew # T1",{{},"RESOURCES",{},5});
        QVERIFY(record);rows<<*record;
        auto step=scanRecord(u"1 process=1 name=\"1\"",{{},"WORK_STEPS",{},7});
        QVERIFY(step);rows<<*step;
        ForwardReferences forward;
        auto idx=references(rows,&forward);
        QCOMPARE(forward.value(5).size(),2);
        QCOMPARE(idx.value({"TRADES","安装"}).first().at.column,18);
        QVERIFY(!idx.contains({"EVENTS","EV3"}));
        QVERIFY(!idx.contains({"TASKS","T1"}));
        QVERIFY(idx.value({"WORK_STEPS","1"}).first().definition);
        QVERIFY(!idx.value({"PROCESSES","1"}).first().definition);
        QVERIFY(!scanRecord(u"T1 name=\"unfinished",{{},"TASKS",{},9}));
    }
    void schemaConditions(){
        const auto sections=languageSchema()["sections"].toObject();
        auto field=[&](QString s,QString k){return sections[s]["fields"][k].toObject();};
        auto valid=[](QByteArray body){return parse(header+body).input.has_value();};
        for(auto s:sections.keys()){
            auto expected=fieldHints(s);
            for(auto key:sectionArguments()[s])expected[key]="positional";
            QCOMPARE(sections[s]["fields"].toObject().keys(),expected.keys());
            for(auto [k,t]:expected.asKeyValueRange()){
                const auto p=field(s,k);
                QVERIFY(p["required"].isBool());
                if(p.contains("default")){QVERIFY(p["default"].isString());QVERIFY(!p["required"].toBool());}
                if(t.contains('/'))QCOMPARE(p["enum"].toArray(),QJsonArray::fromStringList(t.split('/')));
                if(!p.contains("enum"))continue;
                const auto options=p["enum"].toArray();
                if(p["defaultKind"]=="expression"){
                    QCOMPARE(s,"TASKS");QCOMPARE(k,"crew_required");
                    for(auto job:field("TASKS","type").value("enum").toArray()){
                        auto parsed=parse(header+"[TASKS]\nT1 name=\"a\" type="+job.toString().toUtf8());
                        QVERIFY(parsed.input);
                        QCOMPARE(parsed.input->model.tasks.first().crewRequired,p["defaultTrueForTypes"].toArray().contains(job));
                    }
                }else if(p.contains("default"))QVERIFY(options.contains(p["default"]));
                for(auto item:options){
                    auto v=item.toString();
                    if(k=="objective")QCOMPARE(token(optimizationGoal(v)),v);
                    if(k=="resource_leveling")QCOMPARE(token(resourceLevelingMode(v)),v);
                    if(k=="role")QCOMPARE(token(stepRole(v)),v);
                    if(k=="direction")QCOMPARE(token(pathDirection(v)),v);
                    if(k=="spatial")QCOMPARE(token(spatialOccupancy(v)),v);
                    if(k=="type"){
                        if(s=="PATH_NODES")QCOMPARE(token(pathNodeType(v)),v);
                        else if(s=="RESOURCES")QCOMPARE(token(resourceType(v)),v);
                        else QCOMPARE(token(activityType(v)),v);
                    }
                    if(k=="calendar"){
                        if(expected.contains("lag_days"))QCOMPARE(token(lagCalendar(v)),v);
                        else QCOMPARE(token(calendarType(v)),v);
                    }
                    if(k=="status" && (s=="EVENTS" || s=="WORK_STEPS"))QCOMPARE(token(eventStatus(v)),v);
                }
            }
        }
        QCOMPARE(field("DEPENDENCIES","@arrow")["literal"].toString(),"->");
        QCOMPARE(field("RESOURCE_CAPACITY","@date")["type"].toString(),"date");
        QVERIFY(!field("RESOURCE_CAPACITY","@date").contains("references"));
        QVERIFY(field("PROCESSES","@id")["leadingZerosAllowed"].toBool());
        QVERIFY(!field("TASKS","@id")["leadingZerosAllowed"].toBool());
        QCOMPARE(field("TASKS","mode")["requiresByValue"].toObject().value("quantity").toObject().value("independent_crew"),false);
        for(auto k:{"quantity","unit","productivity"})QVERIFY(field("TASKS",k)["requiredWhenActive"].toBool());
        auto quantity=QByteArray("[TASKS]\nT1 name=\"A\" mode=quantity quantity=2 productivity=1 unit=t");
        QVERIFY(valid(quantity));QVERIFY(valid(quantity+" efficiency=0.5"));
        for(auto suffix:{" independent_crew=true"," crew_required=false"," efficiency=2"})QVERIFY(!valid(quantity+suffix));
        for(auto token:{" quantity=2"," productivity=1"," unit=t"})QVERIFY(!valid(QByteArray(quantity).replace(token,"")));
        QVERIFY(!valid("[TASKS]\nT1 name=\"a\" mode=fixed unit=m"));
        auto process=QByteArray("[PROCESSES]\n01 name=\"p\"");
        QVERIFY(valid(process+" productivity=1 unit=m efficiency=1"));
        for(auto suffix:{" efficiency=1"," unit=m"," productivity=2"})QVERIFY(!valid(process+suffix));
        QVERIFY(field("PROCESSES","unit")["requiredWhenActive"].toBool());
        QByteArray resources="[RESOURCES]\nC1 name=\"c\" type=crew crew_demand=1\nE2 name=\"e\" type=equipment\nS3 name=\"s\" type=workface\n";
        QVERIFY(valid(resources));QVERIFY(!valid(QByteArray(resources).replace("equipment","equipment crew_demand=1")));
        QVERIFY(!valid(QByteArray(resources).replace("crew_demand=1","crew_demand=0")));
        auto events=resources+"[TASKS]\nT1 name=\"a\"\n[EVENTS]\nEV2 name=\"e\"";
        QVERIFY(valid(events+" status=planned time=2026-10-01T08:00"));
        QVERIFY(!valid(events+" status=planned"));QVERIFY(!valid(events+" status=pending time=2026-10-01T08:00"));
        auto req=events+"\n[REQUIREMENTS]\nT1 ";
        QVERIFY(!valid(req+"C1"));QVERIFY(valid(req+"E2 occupancy=start phase_minutes=5"));
        QVERIFY(valid(req+"E2 occupancy=until_release release=EV2"));
        for(auto suffix:{"E2 occupancy=finish","E2 occupancy=until_release","E2 release=EV2","E2 phase_minutes=5"})
            QVERIFY(!valid(req+suffix));
        QCOMPARE(field("REQUIREMENTS","@resource")["excludedResourceTypes"].toArray(),QJsonArray{"crew"});
        for(QString section:{"SPACE_STATE","SPACE_EFFECTS","SPACE_CONDITIONS"}){
            auto flags=sections[section]["exactlyOne"].toArray();
            QCOMPARE(flags.size(),6);
            auto start=events+"\n["+section.toUtf8()+"]\n"+(section=="SPACE_STATE"?"S3 at=2026-10-01T08:00":"T1 S3");
            QVERIFY(!valid(start));QVERIFY(!valid(start+" accessible=true closed=false"));
            QVERIFY(!valid(QByteArray(start).replace("T1 S3","T1 E2").replace("S3 at=","E2 at=")+" accessible=true"));
            for(auto flag:flags)QVERIFY(valid(start+" "+flag.toString().toUtf8()+"=true"));
        }
    }
    void schemaFixtures(){
        auto sections=languageSchema()["sections"].toObject();
        QCOMPARE(sections.keys(),sectionArguments().keys());
        for(auto [section,args]:sectionArguments().asKeyValueRange())
            QCOMPARE(sections[section].toObject()["arguments"].toArray(),QJsonArray::fromStringList(args));
        for(auto file:QDir(EXAMPLES_DIR).entryList({"*.pfl"},QDir::Files)){
            ProjectDocument d;
            auto errors=d.open(QString(EXAMPLES_DIR)+file);
            if(file=="invalid.pfl"){QVERIFY(!errors.empty());continue;}
            QVERIFY2(errors.empty(),qPrintable(file));
            for(auto &row:d.records()){
                auto fields=sections[row.at.section].toObject()["fields"].toObject();
                for(auto [k,f]:row.fields.asKeyValueRange()){
                    QVERIFY2(fields.contains(k),qPrintable(row.at.section+"."+k));
                    auto values=fields[k].toObject()["enum"].toArray();
                    QVERIFY2(values.empty() || values.contains(f.value),qPrintable(k+"="+f.value));
                }
            }
            if(file!="coverage.pfl" && file!="native.pfl" && file!="construction.pfl")continue;
            auto index=references(d.records());
            for(auto [key,hits]:index.asKeyValueRange()){
                if(key.first=="TRADES")continue;
                auto copy=d;
                QString next=key.second;
                while(!next.isEmpty() && next.back().isDigit())next.chop(1);
                next+="888";
                auto e=copy.renameSymbol(copy.revision(),key,next);
                QVERIFY2(e.empty(),qPrintable(key.first+" "+key.second+" "+e.value(0).message));
                QCOMPARE(references(copy.records()).value({key.first,next}).size(),hits.size());
                sameAfterRename(*d.snapshot(),*copy.snapshot(),key,888);
                auto changed=copy.bytes();
                QVERIFY(copy.undo());QCOMPARE(copy.bytes(),d.bytes());
                QVERIFY(copy.redo());QCOMPARE(copy.bytes(),changed);
            }
        }
    }
    void structuredDiff(){
        auto check=[](QByteArray a,QByteArray b){
            auto result=lineDiff(a,b);
            QByteArray rebuilt;
            int old=0;
            for(const auto &change:result.lines){
                if(change.oldLine){
                    QCOMPARE(change.oldLine,++old);
                    QCOMPARE(change.bytes,result.before.at(old-1));
                }
                if(change.newLine)rebuilt+=change.bytes;
            }
            QCOMPARE(rebuilt,b);
        };
        check({},{});check("a\n","");check("","b\n");
        check("\xef\xbb\xbf[FORMAT]\r\n# 一\n# 一\n","[FORMAT]\n# 一\r\n# 二");
        auto repeated=QByteArray("same\n").repeated(600);
        check("a\n"+repeated+"z","a\n"+QByteArray("extra\n").repeated(120)+repeated+"z");
        check("head\n"+repeated+"last","head\nlast");
        check("[A]\n1\n[B]\n2\n","[B]\n2\n[A]\n1\n");
        check(repeated,QByteArray("rewrite\n").repeated(700));
        auto big=lineDiff(QByteArray("# a\n").repeated(300000),QByteArray("# b\n").repeated(300000));
        QVERIFY(big.fallback);QVERIFY(big.lines.empty());
    }
    void p11CandidateRejectStaleBase(){
        QTemporaryDir dir;
        ProjectDocument doc,foreign;
        QVERIFY(doc.create(dir.filePath("base.pfl")).empty());
        QVERIFY(foreign.open(doc.filePath()).empty());
        auto stale=doc.candidate();
        QVERIFY(stale.addTask(1,"旧任务").empty());
        auto branch=doc;
        QVERIFY(branch.addEquipment(1,"另一设备").empty());
        QVERIFY(doc.addEquipment(1,"设备").empty());
        auto rev=doc.revision();
        auto bytes=doc.bytes();
        QVERIFY(!doc.commitCandidate(rev,stale).empty());
        QVERIFY(!doc.commitCandidate(rev,branch.candidate()).empty());
        QVERIFY(!doc.commitCandidate(rev,foreign.candidate()).empty());
        QVERIFY(doc.commitCandidate(rev,doc.candidate()).empty());
        QCOMPARE(doc.revision(),rev);
        QCOMPARE(doc.bytes(),bytes);
        QCOMPARE(doc.undoDepth(),1);
        QVERIFY(doc.undo());
        QVERIFY(!doc.commitCandidate(doc.revision(),stale).empty());
        QVERIFY(doc.canRedo() && !doc.dirty() && !doc.changedOnDisk());
    }
    void operationNames(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("a.pfl")).empty());
        auto start=doc.revision();
        QVERIFY(doc.addTask(1,"一").empty());
        QCOMPARE(doc.revision(),start+1);
        QVERIFY(doc.lastOperation().contains("新增任务"));
        QVERIFY(doc.undo());QVERIFY(doc.lastOperation().contains("撤销"));
        QVERIFY(doc.redo());QVERIFY(doc.lastOperation().contains("重做"));
        QVERIFY(doc.undo());QVERIFY(doc.addEquipment(1,"设备").empty());
        QVERIFY(!doc.redo());QVERIFY(doc.lastOperation().contains("资源"));
        auto name=doc.lastOperation();
        QVERIFY(doc.replaceText(doc.revision(),doc.bytes()).empty());
        QCOMPARE(doc.lastOperation(),name);
        auto draft=doc;
        QVERIFY(draft.addTask(1,"候选").empty());
        auto expected=draft.bytes();
        QVERIFY(doc.commitPreview(std::move(draft)));QCOMPARE(doc.bytes(),expected);
        QVERIFY(doc.undo());
        auto stale=doc;QVERIFY(stale.addTask(2,"过期").empty());
        QVERIFY(doc.addEquipment(2,"设备二").empty());
        auto saved=doc.bytes();
        QVERIFY(!doc.commitPreview(std::move(stale)));QCOMPARE(doc.bytes(),saved);
        QVERIFY(doc.open(doc.filePath()).empty());QVERIFY(doc.lastOperation().isEmpty());
    }
    void completionRules(){
        for(auto s:sectionArguments().keys())QVERIFY2(!fieldHints(s).isEmpty(),qPrintable(s));
        Document rows;
        auto raw=header+"[TASKS]\nT1 name=\"父\"\nT2 parent=T1 name=\"子\" type=wait\nT3 name=\"另\" type=wait\n"
            "[EVENTS]\nEV4 name=\"事件\"\n[RESOURCES]\nC1 type=crew name=\"班组\"\nE2 type=equipment name=\"设备\"\n"
            "R3 type=access name=\"通道\"\nS4 type=workface name=\"空间\"\nR5 type=inspector name=\"检查\"\n";
        QVERIFY(parse(raw,{},&rows).input);
        auto options=[&](QString s,QString line){
            return completions(rows,s,line,int(line.size()),99).values.keys();
        };
        QCOMPARE(options("REQUIREMENTS","T2 "),QStringList({"E2","R3","R5","S4"}));
        QCOMPARE(options("SPACE_EFFECTS","EV4 "),QStringList({"R3","S4"}));
        QCOMPARE(options("DEPENDENCIES","T2 -> "),QStringList({"EV4","T3"}));
        QCOMPARE(options("TASKS","T1 parent="),QStringList({"T3"}));
        QVERIFY(options("TASKS","T1 name=\"井#\\\"😀\" # ").empty());
        QVERIFY(!options("TASKS","T1 name=\"井#\\\"😀\" ").contains("name=\"\""));
        QVERIFY(!options("REQUIREMENTS","T2 E2 occupancy=full ").contains("release="));
        QVERIFY(options("REQUIREMENTS","T2 E2 occupancy=until_release ").contains("release="));
        QVERIFY(!options("EVENTS","EV4 status=pending ").contains("time="));
        QCOMPARE(options("PATH_SEGMENTS","1 resource="),QStringList({"R3"}));
        QCOMPARE(options("PATH_SEGMENTS","1 direction="),QStringList({"forward","two_way"}));
        auto mid=completions(rows,"TASKS","T2 type=waX notes=\"😀\" #尾",10,99);
        QCOMPARE(mid.start,8);QCOMPARE(mid.end,11);QVERIFY(mid.values.contains("wait"));
    }
    void repairConflict(){
        QTemporaryDir dir;
        ProjectDocument d;
        QVERIFY(d.create(dir.filePath("before.pfl")).isEmpty());
        auto rev=d.revision();
        auto original=d.bytes();
        QFile disk(dir.filePath("broken.pfl"));
        QVERIFY(disk.open(QIODevice::WriteOnly));
        disk.write("external");
        disk.close();
        QVERIFY(!d.repair(disk.fileName(),"broken",header).empty());
        QCOMPARE(d.revision(),rev);
        QCOMPARE(d.bytes(),original);
        QVERIFY(!d.dirty());
        QVERIFY(!d.repair(disk.fileName(),"external","?").empty());
        QVERIFY(d.repair(disk.fileName(),"external",header).empty());
        QVERIFY(d.dirty());
        QVERIFY(!d.undo());
        QVERIFY(disk.open(QIODevice::ReadOnly));
        QCOMPARE(disk.readAll(),"external");
    }
    void replaceSource(){
        QTemporaryDir dir;
        ProjectDocument d;
        QVERIFY(d.create(dir.filePath("source.pfl")).isEmpty());
        auto rev=d.revision();
        auto original=d.bytes();
        QByteArray next=header+"# 中文😀";
        QVERIFY(d.validateText(rev,next).isEmpty());
        QVERIFY(!d.dirty());
        QVERIFY(d.replaceText(rev,original).isEmpty());
        QVERIFY(!d.undo());
        QVERIFY(d.replaceText(rev,next).isEmpty());
        QVERIFY(!d.replaceText(rev,original).isEmpty());
        for(auto bad:{header+"[",header+char(0),header+char(-1),header+"[DEPENDENCIES]\nT1 -> T2\n"}){
            QVERIFY(!d.validateText(rev+1,bad).isEmpty());
            QVERIFY(!d.replaceText(rev+1,bad).isEmpty());
            QCOMPARE(d.bytes(),next);
            QCOMPARE(d.revision(),rev+1);
        }
        QVERIFY(d.undo());
        QCOMPARE(d.bytes(),original);
        QVERIFY(d.redo());
        QCOMPARE(d.bytes(),next);
    }
    void historyIdentity(){
        Activity a;
        a.id=7;
        a.name="旧任务";
        QCOMPARE(matchTask(&a,nullptr).kind,TaskMatch::Removed);
        QCOMPARE(matchTask(nullptr,&a).kind,TaskMatch::Added);
        QCOMPARE(matchTask(&a,&a).kind,TaskMatch::Same);
        auto b=a;
        ++b.durationMinutes;
        QCOMPARE(matchTask(&a,&b).kind,TaskMatch::Changed);
        for(auto field:{&Activity::parentId,&Activity::processTemplateId,&Activity::workTemplateStepId,
                        &Activity::templateInstanceId,&Activity::routeTemplateId}){
            b=a;
            b.*field=2;
            QVERIFY(!matchTask(&a,&b).compatible());
        }
        b=a;
        b.trade="木工";
        QVERIFY(!matchTask(&a,&b).compatible());
        b=a;
        b.name="新任务";
        QVERIFY(!matchTask(&a,&b).compatible());
    }
    void selectedLibraryAndMappedHistory(){
        QTemporaryDir dir;
        auto file=[&](QString name,QByteArray body){
            QFile f(dir.filePath(name));
            if(!f.open(QIODevice::WriteOnly))return QString();
            f.write(header+body);
            return f.fileName();
        };
        ProjectDocument source,target;
        auto library=file("library.pfl","[TRADES]\n"
            "name=\"木工\" color=\"#112233\"\n"
            "[PROCESSES]\n"
            "1 name=\"支模\" trade=\"木工\"\n"
            "2 name=\"拆模\"\n"
            "[WORK_STEPS]\n"
            "1 process=1 name=\"测量\"\n"
            "2 process=1 name=\"安装\"\n"
            "3 process=2 name=\"拆除\"\n"
            "[STEP_LINKS]\n"
            "1 from=1 to=2\n"
            "[PROCESS_LINKS]\n"
            "1 from=1 to=2\n");
        auto project=file("project.pfl","[TRADES]\n"
            "name=\"木工\" color=\"#445566\"\n"
            "[PROCESSES]\n"
            "1 name=\"支模\"\n"
            "[TASKS]\n"
            "T1 name=\"准备\" duration=1h crew_required=false\n");
        QVERIFY(source.open(library).empty());
        QVERIFY(target.open(project).empty());
        auto bytes=target.bytes();
        auto changes=target.copyProcesses(source,{1});
        QVERIFY(target.applyChanges(target.revision(),changes).empty());
        QCOMPARE(target.snapshot()->catalog.steps.size(),2);
        QCOMPARE(target.snapshot()->catalog.stepLinks.size(),1);
        QVERIFY(target.snapshot()->catalog.processLinks.empty());
        QCOMPARE(target.snapshot()->catalog.steps[1].templateId,2);
        QVERIFY(target.bytes().contains("#445566"));
        QVERIFY(!target.bytes().contains("#112233"));
        QVERIFY(target.undo());
        QCOMPARE(target.bytes(),bytes);
        QVERIFY(target.applyChanges(target.revision(),target.copyProcesses(source,{1,2})).empty());
        QCOMPARE(target.snapshot()->catalog.processLinks[1].predecessor,2);
        QCOMPARE(target.snapshot()->catalog.processLinks[1].successor,3);
        QVERIFY(QFile::remove(library));
        QVERIFY(target.save().empty());
        QVERIFY(target.open(project).empty());
        auto previous=*target.snapshot();
        auto result=solve(previous);
        QVERIFY(result.publishable());
        auto durationBytes=target.candidate();
        auto editedTask=target.snapshot()->model.tasks.first();
        editedTask.durationMinutes=120;
        auto durationErrors=durationBytes.editTask(editedTask,{},false,false,false,{});
        QVERIFY2(durationErrors.empty(),qPrintable(durationErrors.isEmpty()?"":durationErrors.first().message));
        QVERIFY(target.commitCandidate(target.revision(),durationBytes,"编辑任务 T1").empty());
        auto edited=target.bytes();
        QStringList preview;
        auto revision=target.revision();
        auto invalid=result;
        invalid.crewAssignments[1]=9876;
        QVERIFY(!target.importBaseline(target.filePath(),previous,invalid,preview).empty());
        QVERIFY(preview.join("").contains("班组"));
        invalid=result;
        invalid.productiveIntervals[1]={{result.dates[1].finish,result.dates[1].start}};
        QVERIFY(!target.importBaseline(target.filePath(),previous,invalid,preview).empty());
        QCOMPARE(target.revision(),revision);
        QVERIFY(target.importBaseline(target.filePath(),previous,result,preview).empty());
        QVERIFY(preview.size()>1);
        QCOMPARE(target.snapshot()->model.tasks.first().durationMinutes,120);
        QVERIFY(target.snapshot()->model.tasks.first().previousDates.has_value());
        QVERIFY(target.undo());
        QCOMPARE(target.bytes(),edited);
        QVERIFY(target.redo());
        QVERIFY(target.save().empty());
        QVERIFY(target.open(project).empty());
        QVERIFY(target.snapshot()->model.tasks.first().previousDates.has_value());
    }
    void compoundChanges(){
        QTemporaryDir dir;
        QFile file(dir.filePath("edit.pfl"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        auto original=QByteArray("\xef\xbb\xbf")+header+R"([TRADES]
name="安装" color="#335577" sort_order=1
[RESOURCES]
C1 type=crew name="甲" skills="安装"
[PROCESSES]
1 name="施工" trade="安装"
[TASKS]
T1   name="甲" trade="安装"  # 原文
[PATH_NODES]
1 name="入口" type=entrance
2 name="现场" type=workface
)";
        original.replace("\n","\r\n");
        file.write(original);
        file.close();
        ProjectDocument doc;
        QVERIFY(doc.open(file.fileName()).isEmpty());
        auto rev=doc.revision();
        QVERIFY(doc.changeTrade(rev,"安装","电工","#123456",2).isEmpty());
        auto changed=doc.bytes();
        QCOMPARE(changed.count("电工"),4);
        QVERIFY(changed.contains("T1   name=\"甲\" trade=\"电工\"  # 原文\r\n"));
        QVERIFY(!doc.applyChanges(rev,{}).isEmpty());
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),original);
        Record segment,access;
        segment.at.section="PATH_SEGMENTS";
        segment.fields={{"@id",{{},"1"}},{"name",{{},"现场",true}},{"from",{{},"1"}},{"to",{{},"2"}},{"resource",{{},"R2"}}};
        access.at.section="RESOURCES";
        access.fields={{"@id",{{},"R2"}},{"name",{{},"东\"门",true}},{"type",{{},"access"}}};
        rev=doc.revision();
        QVERIFY(!doc.applyChanges(rev,{{{},segment}}).isEmpty());
        QCOMPARE(doc.revision(),rev);
        QVERIFY(doc.redo());
        QCOMPARE(doc.bytes(),changed);
        QVERIFY(doc.applyChanges(doc.revision(),{{{},segment},{{},access}}).isEmpty());
        QVERIFY(doc.snapshot()->catalog.segments.contains(1));
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),changed);
        QVERIFY(doc.redo());
        QVERIFY(doc.save().isEmpty());
        QVERIFY(doc.open(file.fileName()).isEmpty());
        QVERIFY(doc.snapshot()->catalog.segments.contains(1));
    }
    void taskLifecycle(){
        QTemporaryDir dir;
        QFile file(dir.filePath("life.pfl"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(header+"[TASKS]\nT1 name=\"施工\"\nT2 name=\"施工\"\n[RESOURCES]\n");
        for(int i=1;i<=16;++i)file.write("S"+QByteArray::number(i)+" name=\"面\" type=workface\n");
        file.close();
        ProjectDocument doc;
        QVERIFY(doc.open(file.fileName()).isEmpty());
        auto original=doc.bytes();
        QVERIFY(doc.moveTask(2,1,{}).isEmpty());
        QVERIFY(!doc.moveTask(1,2,{}).isEmpty());
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),original);
        QVERIFY(doc.split(1,{{1,10}}).isEmpty());
        auto rev=doc.revision();
        QVERIFY(doc.split(1,{{1,30}}).isEmpty());
        QCOMPARE(doc.revision(),rev);
        QMap<int,int> faces;
        for(int i=1;i<=16;++i)faces[i]=30;
        QVERIFY(doc.split(1,faces).isEmpty());
        QCOMPARE(doc.taskDescendants(1).size(),16);
        auto before=doc.bytes();
        auto ordered=doc.taskDescendants(1);
        QVERIFY(doc.sequenceFaces(doc.revision(),1,ordered,2,LagCalendar::Workday).isEmpty());
        QCOMPARE(doc.snapshot()->model.dependencies.size(),15);
        std::reverse(ordered.begin(),ordered.end());
        QVERIFY(!doc.sequenceFaces(doc.revision(),1,ordered,2,LagCalendar::Workday).isEmpty());
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),before);
        QVector<ProjectDocument::Change> changes;
        for(auto r:doc.subtreeRecords(1))changes.append(ProjectDocument::Change{r,{}});
        QVERIFY(doc.applyChanges(doc.revision(),changes).isEmpty());
        QCOMPARE(doc.snapshot()->model.tasks.size(),1);
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),before);
    }
    void workfaceCommands(){
        QTemporaryDir dir;
        QFile f(dir.filePath("split.pfl"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        auto initial=header+"[TASKS]\nT1 name=\"地面\"\nT2 name=\"墙面\"\n"
            "[RESOURCES]\nS1 type=workface name=\"东\"\nS2 type=workface name=\"西\"\nE3 type=equipment name=\"吊车\"\n";
        f.write(initial);
        f.close();
        ProjectDocument doc;
        QVERIFY(doc.open(f.fileName()).isEmpty());
        QVERIFY(!doc.split(1,{{1,10},{3,20}}).isEmpty());
        QCOMPARE(doc.bytes(),initial);
        QVERIFY(doc.split(1,{{1,10},{2,20}}).isEmpty());
        QVERIFY(doc.split(2,{{1,15},{2,25}}).isEmpty());
        QVERIFY(doc.flow(1,2,1).isEmpty());
        QCOMPARE(doc.snapshot()->model.dependencies.size(),2);
        QVERIFY(!doc.flow(2,1,1).isEmpty());
        const auto beforeEdit=doc.bytes();
        auto summary=doc.snapshot()->model.tasks.first();
        summary.name="楼层地面";
        summary.durationMinutes=9;
        QVERIFY(!doc.editTask(summary,{3},false,true,false,{},false,true).isEmpty());
        QCOMPARE(doc.bytes(),beforeEdit);
        summary.durationMinutes=31;
        QVERIFY(doc.editTask(summary,{3},false,true,false,{},false,true).isEmpty());
        const auto edited=doc.snapshot()->model.tasks;
        QCOMPARE(edited[2].name,"地面");
        QCOMPARE(edited[3].name,"地面");
        QCOMPARE(edited[2].durationMinutes,16);
        QCOMPARE(edited[3].durationMinutes,15);
        QCOMPARE(edited[2].requirements.first().resourceId,1);
        QCOMPARE(edited[3].requirements.first().resourceId,2);
        QCOMPARE(edited[2].requirements.last().resourceId,3);
        QCOMPARE(edited[3].requirements.last().resourceId,3);
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),beforeEdit);
        QVERIFY(doc.undo());
        QVERIFY(doc.undo());
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),initial);
    }
    void nativeProject(){
        QFile f(QString(EXAMPLES_DIR)+"native.pfl");
        QVERIFY(f.open(QIODevice::ReadOnly));
        auto raw=f.readAll();
        ProjectDocument doc;
        QVERIFY(doc.open(f.fileName()).isEmpty());
        auto gap=raw+"\n[ROUTE_STEPS]\n2 route=1 segment=1 sort_order=2 duration_minutes=10\n";
        QVERIFY(parse(gap,f.fileName()).input);
        QVERIFY(!doc.validateText(doc.revision(),gap).isEmpty());
        QVERIFY(!doc.replaceText(doc.revision(),gap).isEmpty());
        Record back;
        for(const auto &r:doc.records())if(r.at.section=="ROUTE_STEPS")back=r;
        back.fields["@id"].value="2";
        back.fields["sort_order"].value="2";
        QVERIFY(!doc.insertRecord(back).isEmpty());
        QCOMPARE(doc.bytes(),raw);
        back.fields["reverse"].value="true";
        QVERIFY(doc.insertRecord(back).isEmpty());
        QVERIFY(doc.instantiate(1,true,"往返").isEmpty());
        auto route=doc.detachRoute(1);
        QVERIFY(doc.applyChanges(doc.revision(),route).isEmpty());
        QCOMPARE(doc.snapshot()->model.dependencies.size(),2);
        QVERIFY(doc.snapshot()->catalog.routes.empty());
        QVERIFY(!doc.snapshot()->model.tasks.last().routeTemplateId);
        QVERIFY(doc.undo());
        QVERIFY(doc.undo());
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),raw);
        QVERIFY(doc.copyProcesses(doc,{999}).isEmpty());
        QCOMPARE(doc.copyProcesses(doc,{1}).size(),doc.copyProcesses(doc).size());
        auto imports=doc.copyProcesses(doc);
        QVERIFY(doc.applyChanges(doc.revision(),imports).isEmpty());
        QCOMPARE(doc.snapshot()->catalog.steps.size(),4);
        QCOMPARE(doc.snapshot()->catalog.steps[3].templateId,2);
        QCOMPARE(doc.snapshot()->catalog.stepLinks[2].predecessor,3);
        QCOMPARE(doc.snapshot()->model.tasks.size(),3);
        QVERIFY(doc.undo());
        auto detachPlan=doc.planDetachProcess(1,true);
        QVERIFY2(detachPlan.diagnostics.isEmpty(),qPrintable(detachPlan.diagnostics.isEmpty()?"":detachPlan.diagnostics.first().message));
        QVERIFY(!detachPlan.changes.isEmpty());
        QVERIFY(doc.applyChanges(doc.revision(),detachPlan.changes).isEmpty());
        QCOMPARE(doc.snapshot()->model.tasks.size(),3);
        QCOMPARE(doc.snapshot()->model.dependencies.size(),1);
        QCOMPARE(doc.snapshot()->model.dependencies.first().predecessor,2);
        QCOMPARE(doc.snapshot()->model.dependencies.first().successor,3);
        QCOMPARE(doc.snapshot()->model.dependencies.first().sourceType,QString("manual"));
        QVERIFY(!doc.snapshot()->model.dependencies.first().templateRelationId);
        QVERIFY(!doc.snapshot()->model.dependencies.first().workTemplateStepRelationId);
        QVERIFY(!doc.snapshot()->model.tasks.last().processTemplateId);
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),raw);
        auto earliest=doc.snapshot()->model.projectStart.addDays(1);
        QVERIFY(doc.instantiate(1,false,"单项",1,earliest,true).isEmpty());
        auto created=doc.snapshot()->model.tasks.last();
        QCOMPARE(created.parentId.value(),1);
        QCOMPARE(created.earliestStart,earliest);
        QVERIFY(!created.templateInstanceId);
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),raw);
        QVERIFY(!doc.instantiate(1,false,"不可覆盖",2).isEmpty());
        QCOMPARE(doc.bytes(),raw);
        QVERIFY(doc.instantiate(1,false,"二层",{},earliest).isEmpty());
        for(const auto &a:SchedulingEngine::normalize(doc.snapshot()->model).tasks)
            if(a.id>created.id)QVERIFY(a.earliestStart>=earliest);
        QCOMPARE(doc.snapshot()->model.dependencies.size(),2);
        QVERIFY(doc.instantiate(1,true,"运输",{},earliest).isEmpty());
        for(const auto &a:SchedulingEngine::normalize(doc.snapshot()->model).tasks)
            if(a.routeTemplateId && a.id>created.id)QVERIFY(a.earliestStart>=earliest);
        QCOMPARE(doc.snapshot()->model.tasks.last().requirements.first().resourceId,1);
        QVERIFY(doc.undo());
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),raw);
        auto p=parse(raw);
        QVERIFY(p.input);
        const auto &i=*p.input;
        QCOMPARE(i.model.dependencies.size(),1);
        QCOMPARE(i.model.dependencies.first().workTemplateStepRelationId.value(),1);
        QCOMPARE(i.model.availableResources->first().pathSegmentId.value(),1);
        auto canonical=encode(i);
        auto again=parse(canonical);
        QVERIFY(again.input);
        QCOMPARE(encode(*again.input),canonical);
        QCOMPARE(again.input->catalog.trades["安装"].color,"#335577");
        auto invalid=parse(QByteArray(raw).replace("segment=1","segment=55"),"broken.pfl");
        QVERIFY(!invalid.input);
        QCOMPARE(invalid.diagnostics.first().at.section,"ROUTE_STEPS");
        QCOMPARE(invalid.diagnostics.first().at.file,"broken.pfl");
        QCOMPARE(invalid.diagnostics.first().at.entity,"1");
        QVERIFY(invalid.diagnostics.first().at.line>1);
        auto result=solve(i);
        auto json=resultFile(result,"工程");
        auto restored=readResult(json,i,"工程");
        QCOMPARE(restored.dates,result.dates);
        QCOMPARE(restored.producerBuild.size(),64);
        auto other=result;
        other.producerBuild=QString(64,'a');
        QCOMPARE(readResult(resultFile(other,"移动"),i,"移动").producerBuild,other.producerBuild);
        auto damaged=json;
        damaged.replace(result.producerBuild.toUtf8(),other.producerBuild.toUtf8());
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,readResult(damaged,i,"工程"));
        other.producerBuild.clear();
        auto old=resultFile(other,"工程");
        QVERIFY(readResult(old,i,"工程").producerBuild.isEmpty());
        QCOMPARE(restored.inputDigest,result.inputDigest);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,readResult(json.left(30),i,"工程"));
        auto edit=i;
        edit.catalog.trades.clear();
        QCOMPARE(fingerprint(edit),fingerprint(i));
        ++edit.options.maxIterations;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,readResult(json,edit,"工程"));
    }
    void boundedReads(){
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,readEnvelope(QByteArray(300,'[')));
        QTemporaryFile file;
        QVERIFY(file.open());
        QCOMPARE(file.write("abcd"),4);
        file.close();
        QCOMPARE(readBounded(file.fileName(),4),"abcd");
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,readBounded(file.fileName(),3));
        QCOMPARE(decodeBounded("YQ==",1),"a");
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,decodeBounded("YQ==",0));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,decodeBounded("!!!!",3));
    }
    void desktopDurationTransaction(){
        QTemporaryDir dir;
        const QString path=dir.filePath("工期.pfl");
        QByteArray original="\xef\xbb\xbf"+header+
            "[RESOURCES]\n"
            "C1 type=crew name=\"班组\"\n"
            "S2 type=workface name=\"作业面\"\n"
            "[TRADES]\n"
            "name=\"木工\" color=\"#123456\"\n"
            "[TASKS]\n"
            "  T1 name=\"工 # 一\" trade=\"木工\" duration=2h crew_required=false # 保留\n"
            "  T2 name=\"缺省工期\" crew_required=false # 缺省\n"
            "  T3 name=\"子项\" duration=1h crew_required=false # 子项\n"
            "[REQUIREMENTS]\n"
            "T1 S2 demand=1\n"
            "[DEPENDENCIES]\n"
            "T1 -> T3 lag_days=1 calendar=workday category=legal source=manual\n";
        original.replace("\n","\r\n");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(original),original.size());
        file.close();
        ProjectDocument doc;
        QVERIFY(doc.open(path).isEmpty());
        QCOMPARE(doc.snapshot()->model.tasks.size(),3);
        const auto taskById=[&](int id){
            auto snapshot=doc.snapshot();
            if(snapshot)for(const auto &a:snapshot->model.tasks)if(a.id==id)return a;
            return Activity{};
        };
        auto task=taskById(1);
        QCOMPARE(task.requirements.size(),1);
        QCOMPARE(task.resources.size(),0);
        QVector<int> resources{task.requirements.first().resourceId};
        task.durationMinutes=90;
        auto draft=doc.candidate();
        auto errors=draft.editTask(task,resources,false,false,false,{});
        QVERIFY2(errors.empty(),qPrintable(errors.isEmpty()?"":errors.first().message));
        QCOMPARE(doc.bytes(),original);
        QVERIFY(doc.commitCandidate(doc.revision(),draft,"编辑任务 T1").empty());
        auto expected=QByteArray(original).replace("duration=2h","duration=90min");
        QCOMPARE(doc.bytes(),expected);
        QCOMPARE(doc.snapshot()->model.tasks.first().durationMinutes,90);
        QCOMPARE(doc.snapshot()->model.tasks.first().requirements.size(),1);
        QCOMPARE(doc.snapshot()->model.dependencies.size(),1);
        const QStringList expectedComments{"# 保留","# 缺省","# 子项"};
        QCOMPARE(doc.snapshot()->comments,expectedComments);
        auto revision=doc.revision();
        auto depth=doc.undoDepth();
        auto invalid=task;
        invalid.durationMinutes=0;
        auto bad=draft;
        auto invalidErrors=bad.editTask(invalid,resources,false,false,false,{});
        QVERIFY(!invalidErrors.isEmpty());
        QCOMPARE(doc.bytes(),expected);
        QCOMPARE(doc.revision(),revision);
        QCOMPARE(doc.undoDepth(),depth);
        QVERIFY(doc.save().isEmpty());
        QCOMPARE(QFileInfo(file).size(),qint64(expected.size()));
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),original);
        QVERIFY(doc.redo());
        QCOMPARE(doc.bytes(),expected);
        // A task whose row omits duration gets the field inserted without touching neighbours.
        auto omitted=taskById(2);
        QCOMPARE(omitted.durationMinutes,480);
        omitted.durationMinutes=45;
        auto omittedDraft=doc.candidate();
        errors=omittedDraft.editTask(omitted,{},false,false,false,{});
        QVERIFY2(errors.empty(),qPrintable(errors.isEmpty()?"":errors.first().message));
        QVERIFY(doc.commitCandidate(doc.revision(),omittedDraft,"编辑任务 T2").empty());
        auto inserted=doc.bytes();
        QVERIFY(inserted.contains("  T2 name=\"缺省工期\" crew_required=false duration=45min # 缺省\r\n"));
        QCOMPARE(doc.snapshot()->model.tasks[1].durationMinutes,45);
        QCOMPARE(doc.snapshot()->model.tasks[2].durationMinutes,60);
        QCOMPARE(doc.snapshot()->model.dependencies.size(),1);
        // A candidate prepared before another edit cannot overwrite the new document.
        auto stale=doc.candidate();
        auto staleTask=taskById(1);
        staleTask.durationMinutes=120;
        QVERIFY(stale.editTask(staleTask,resources,false,false,false,{}).empty());
        auto branch=doc.candidate();
        auto child=taskById(3);
        child.durationMinutes=30;
        auto childDraftErrors=branch.editTask(child,{},false,false,false,{});
        QVERIFY2(childDraftErrors.empty(),qPrintable(childDraftErrors.isEmpty()?"":childDraftErrors.first().message));
        QVERIFY(doc.commitCandidate(doc.revision(),branch,"编辑任务 T3").empty());
        auto branchBytes=doc.bytes();
        auto branchRevision=doc.revision();
        QVERIFY(!doc.commitCandidate(doc.revision(),stale,"编辑任务 T1").empty());
        QCOMPARE(doc.bytes(),branchBytes);
        QCOMPARE(doc.revision(),branchRevision);
        QVERIFY(doc.save().isEmpty());
        QVERIFY(doc.open(path).isEmpty());
        QCOMPARE(doc.bytes(),branchBytes);
        QCOMPARE(doc.snapshot()->model.tasks.first().durationMinutes,90);
        QCOMPARE(doc.snapshot()->model.tasks.last().durationMinutes,30);
    }
    void documentTransaction(){
        QTemporaryDir dir;
        const QString path=dir.filePath("工程.pfl");
        QByteArray original="\xef\xbb\xbf"+header+"[TASKS]\n  T1 name=\"工 # 一\" duration=2h # 保留\n";
        original.replace("\n","\r\n");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(original),original.size());
        file.close();
        ProjectDocument doc;
        QVERIFY(doc.open(path).isEmpty());
        QCOMPARE(doc.snapshot()->comments,QStringList{"# 保留"});
        auto formatted=encode(*doc.snapshot());
        QVERIFY(formatted.startsWith("# 保留\n"));
        QCOMPARE(encode(*parse(formatted).input),formatted);
        const auto beforeEdit=doc.snapshot()->model.tasks.first();
        auto editDraft=doc.candidate();
        auto edited=beforeEdit;
        edited.durationMinutes=90;
        QVector<int> editResources;
        for(const auto &q:edited.requirements)editResources<<q.resourceId;
        QVERIFY(doc.bytes().contains("duration=2h"));
        auto editErrors=editDraft.editTask(edited,editResources,false,false,false,{});
        QVERIFY2(editErrors.empty(),qPrintable(editErrors.isEmpty()?"":editErrors.first().message));
        QVERIFY(doc.commitCandidate(doc.revision(),editDraft,"编辑任务 T1").empty());
        QVERIFY(doc.dirty());
        QCOMPARE(doc.bytes(),QByteArray(original).replace("2h","90min"));
        auto revision=doc.revision();
        auto invalidDraft=doc.candidate();
        auto invalidTask=edited;
        invalidTask.durationMinutes=0;
        QVERIFY(!invalidDraft.editTask(invalidTask,editResources,false,false,false,{}).isEmpty());
        QCOMPARE(doc.revision(),revision);
        QVERIFY(doc.undo());
        QVERIFY(!doc.dirty());
        QCOMPARE(doc.bytes(),original);
        QVERIFY(doc.redo());
        QVERIFY(doc.save().isEmpty());
        QVERIFY(!doc.dirty());
        QVERIFY(doc.undo());
        QVERIFY(doc.dirty());
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("# external");
        file.close();
        QVERIFY(!doc.save().isEmpty());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(),"# external");
        file.close();
        auto local=doc.bytes();
        QVERIFY(!doc.open(path).isEmpty());
        QCOMPARE(doc.bytes(),local);
        QVERIFY(doc.dirty());
        QVERIFY(file.remove());
        QVERIFY(!doc.save().isEmpty());
        QVERIFY(!QFileInfo::exists(path));
        auto copy=dir.filePath("副本.pfl");
        QVERIFY(doc.saveAs(copy).isEmpty());
        QVERIFY(!doc.dirty());
        QVERIFY(!doc.saveAs(copy).isEmpty());
        QVERIFY(doc.open(copy).isEmpty());
        QCOMPARE(doc.bytes(),local);
        QVERIFY(!doc.undo());
    }
private:
    static void verifyFsDates(const Input &input){
        const auto result=solve(input);
        const auto &calendar=input.model.calendar;
        for(const auto &edge:input.model.dependencies){
            const auto finish=result.dates.value(edge.predecessor).finish;
            const auto start=result.dates.value(edge.successor).start;
            QVERIFY(finish.isValid() && start.isValid());
            const auto earliest=edge.calendar==LagCalendar::Workday
                ?calendar.addMilliseconds(finish,qRound64(edge.lagDays*calendar.dailyMinutes()*60000))
                :finish.addMSecs(qRound64(edge.lagDays*86400000));
            QVERIFY(earliest.isValid() && start>=earliest);
        }
    }
private slots:
    void splitWholeConstraints(){
        QTemporaryDir dir;
        QFile file(dir.filePath("split-whole.pfl"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(header+R"(
[RESOURCES]
S1 type=workface name="东"
S2 type=workface name="南"
S3 type=workface name="西"
S4 type=workface name="北"
E9 type=equipment name="吊车" capacity=10
[TASKS]
T1 name="前置一" duration=2h crew_required=false
T2 name="待拆" duration=3h crew_required=false
T3 name="后继" duration=2h crew_required=false
T4 name="前置二" duration=2h crew_required=false
T7 name="第二后继" duration=1h crew_required=false
T8 name="局部前置" duration=1h crew_required=false
[REQUIREMENTS]
T2 E9 demand=0.5 occupancy=start phase_minutes=10
[DEPENDENCIES]
T1 -> T2 lag_days=1 calendar=workday category=inspection source=manual
T4 -> T2 lag_days=1 calendar=calendar_day category=material source=manual
T2 -> T3 lag_days=2 calendar=workday category=handover source=manual
T2 -> T7 lag_days=1 calendar=calendar_day category=inspection source=manual
)");
        file.close();
        ProjectDocument doc;
        QVERIFY2(doc.open(file.fileName()).isEmpty(),"sample parses");
        auto original=doc.bytes();
        auto rev=doc.revision();
        auto errors=doc.split(2,{{1,60},{2,120},{3,180}});
        QVERIFY2(errors.isEmpty(),qPrintable(errors.isEmpty()?"":errors.first().message));
        QCOMPARE(doc.revision(),rev+1);
        auto input=doc.snapshot();
        QVERIFY(input);
        QVector<int> children;
        for(const auto &a:input->model.tasks)if(a.parentId==2)children.append(a.id);
        QCOMPARE(children.size(),3);
        QCOMPARE(doc.taskDescendants(2).size(),3);
        QCOMPARE(input->model.dependencies.size(),12);
        verifyFsDates(*input);
        QMap<QPair<int,int>,Dependency> deps;
        for(const auto &d:input->model.dependencies){
            QVERIFY(d.predecessor!=2 && d.successor!=2);
            QCOMPARE(d.sourceType,QString("manual"));
            QVERIFY(!d.templateRelationId && !d.workTemplateStepRelationId);
            deps[{d.predecessor,d.successor}]=d;
        }
        for(int child:children){
            QVERIFY(deps.contains({1,child}));
            const auto incomingFirst=deps[{1,child}];
            QCOMPARE(incomingFirst.lagDays,1.0);
            QCOMPARE(incomingFirst.calendar,LagCalendar::Workday);
            QCOMPARE(incomingFirst.category,QString("inspection"));
            QVERIFY(deps.contains({4,child}));
            const auto incomingSecond=deps[{4,child}];
            QCOMPARE(incomingSecond.calendar,LagCalendar::CalendarDay);
            QCOMPARE(incomingSecond.category,QString("material"));
            QVERIFY(deps.contains({child,3}));
            QVERIFY(deps.contains({child,7}));
            const auto outgoing=deps[{child,3}];
            QCOMPARE(outgoing.lagDays,2.0);
            QCOMPARE(outgoing.calendar,LagCalendar::Workday);
            const auto &childTask=input->model.tasks.at(
                std::find_if(input->model.tasks.cbegin(),input->model.tasks.cend(),
                    [&](const Activity &a){return a.id==child;})-input->model.tasks.cbegin());
            bool sharedKept=false;
            for(const auto &q:childTask.requirements)if(q.resourceId==9){
                sharedKept=true;
                QCOMPARE(q.demand,0.5);
                QCOMPARE(q.occupancy,OccupancyMode::StartPhase);
                QCOMPARE(q.phaseMinutes,10);
            }
            QVERIFY(sharedKept);
        }
        auto result=solve(*input);
        for(int child:children){
            QVERIFY2(result.dates.contains(child),"child scheduled");
            QVERIFY(result.dates[child].start>result.dates[1].finish);
            QVERIFY(result.dates[child].start>result.dates[4].finish);
            QVERIFY(result.dates[3].start>result.dates[child].finish);
        }
        // A supplement split inherits only uniform whole-task relations.
        doc.undo();
        QCOMPARE(doc.bytes(),original);
        QVERIFY(doc.split(2,{{1,60},{2,120}}).isEmpty());
        Record local;
        local.at.section="DEPENDENCIES";
        local.fields["@id"].value="T8";
        local.fields["@arrow"].value="->";
        local.fields["@to"].value="T"+QString::number(children.first());
        QVERIFY(doc.applyChanges(doc.revision(),{ProjectDocument::Change{{},local}}).isEmpty());
        auto beforeSupplement=doc.snapshot();
        QCOMPARE(beforeSupplement->model.dependencies.size(),9);
        QVERIFY(!doc.split(2,{{3,30}}).isEmpty());
        QVERIFY2(doc.split(2,{{3,30}},ProjectDocument::SplitPolicy::CopyCommon).isEmpty(),"supplement succeeds");
        auto supplemented=doc.snapshot();
        QVERIFY(supplemented);
        int added=0;
        QSet<int> beforeIds;
        for(const auto &a:beforeSupplement->model.tasks)beforeIds.insert(a.id);
        int newId=0;
        for(const auto &a:supplemented->model.tasks)if(!beforeIds.contains(a.id)){newId=a.id;++added;}
        QCOMPARE(added,1);
        QMap<QPair<int,int>,Dependency> newDeps;
        for(const auto &d:supplemented->model.dependencies)newDeps[{d.predecessor,d.successor}]=d;
        QVERIFY(newDeps.contains({1,newId}));
        QVERIFY(newDeps.contains({4,newId}));
        QVERIFY(newDeps.contains({newId,3}));
        QVERIFY(!newDeps.contains({8,newId}));
        QVERIFY(newDeps.contains({8,children.first()}));
        QCOMPARE(supplemented->model.dependencies.size(),13);
        // Supplementary local surviving edge on the old children is untouched.
        QVERIFY(doc.undo());
        QCOMPARE(doc.snapshot()->model.dependencies.size(),9);
        // Repeated split of already existing workfaces is a no-op.
        auto repeatedRev=doc.revision();
        QVERIFY(doc.split(2,{{1,60}}).isEmpty());
        QCOMPARE(doc.revision(),repeatedRev);
    }
    void splitEventAndRejections(){
        QTemporaryDir dir;
        QFile file(dir.filePath("split-event.pfl"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(header+R"(
[EVENTS]
EV1 name="交底" status=occurred time=2026-10-01T08:00
[RESOURCES]
S1 type=workface name="东"
S2 type=workface name="西"
[TASKS]
T2 name="施工" duration=4h crew_required=false
T3 name="验收" duration=1h crew_required=false
[DEPENDENCIES]
EV1 -> T2 lag_days=0 calendar=calendar_day category=process source=manual
T2 -> T3 lag_days=1 calendar=workday category=inspection source=manual
)");
        file.close();
        ProjectDocument doc;
        QVERIFY(doc.open(file.fileName()).isEmpty());
        auto original=doc.bytes();
        QVERIFY(doc.split(2,{{1,120},{2,120}}).isEmpty());
        auto input=doc.snapshot();
        QCOMPARE(input->model.dependencies.size(),4);
        int childA=0,childB=0;
        for(const auto &d:input->model.dependencies){
            if(d.predecessor==1){QVERIFY(d.successor!=2);if(!childA)childA=d.successor;else childB=d.successor;}
            else QVERIFY(d.predecessor!=2 && d.successor==3);
        }
        QVERIFY(childA && childB && childA!=childB);
        verifyFsDates(*input);
        auto result=solve(*input);
        QVERIFY(result.dates.contains(childA) && result.dates.contains(childB));
        for(int child:{childA,childB}){
            QVERIFY(result.dates[child].start>=result.dates[1].finish);
            QVERIFY(result.dates[3].start>result.dates[child].finish);
        }
        // Unsupported references are rejected without changing bytes or revisions.
        doc.undo();
        QCOMPARE(doc.bytes(),original);
        auto rejectCase=[&](QString extra,const QString &message){
            QTemporaryDir local;
            QFile f(local.filePath("reject.pfl"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(header+extra.toUtf8());
            f.close();
            ProjectDocument rejected;
            auto openErrors=rejected.open(f.fileName());
            QVERIFY2(openErrors.isEmpty(),qPrintable(openErrors.isEmpty()?"":openErrors.first().message));
            auto before=rejected.bytes();
            auto beforeRev=rejected.revision();
            auto errs=rejected.split(2,{{1,60}});
            QVERIFY2(!errs.isEmpty(),qPrintable(message));
            QCOMPARE(rejected.bytes(),before);
            QCOMPARE(rejected.revision(),beforeRev);
            QVERIFY(!rejected.undo());
        };
        rejectCase(R"(
[RESOURCES]
S1 type=workface name="东"
S2 type=workface name="西"
[TASKS]
T2 name="施工"
[ACTUALS]
T2 status=not_started
)", "actuals reject split");
        rejectCase(R"(
[RESOURCES]
S1 type=workface name="东"
S2 type=workface name="西"
[TASKS]
T2 name="施工"
[REQUIREMENTS]
T2 S1
)", "workface binding reject split");
        rejectCase(R"(
[RESOURCES]
S1 type=workface name="东"
S2 type=workface name="西"
[PROCESSES]
1 name="工序"
[WORK_STEPS]
1 process=1 name="步骤"
[TASKS]
T2 name="施工" process=1 instance=T2
[WORK_STEPS]
2 process=1 name="步骤二"
)", "template instance reject split");
        rejectCase(R"(
[RESOURCES]
S1 type=workface name="东"
S2 type=workface name="西"
[TASKS]
T2 name="施工" duration=4h mode=quantity quantity=10 unit=m2 productivity=1
)", "quantity mode reject split");
    }
    void splitSupplementNeedsChoice(){
        QTemporaryDir dir;
        QFile file(dir.filePath("one-face.pfl"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("\xef\xbb\xbf"+QByteArray(header).replace("\n","\r\n")+
                   "# local FS\r\n[RESOURCES]\r\nS1 type=workface name=\"东\"\r\nS2 type=workface name=\"西\"\r\n"
                   "[TASKS]\r\nT1 name=\"局部\" duration=1h\r\nT2 name=\"施工\" duration=2h\r\n");
        file.close();
        ProjectDocument doc;
        QVERIFY(doc.open(file.fileName()).isEmpty());
        QVERIFY(doc.split(2,{{1,60}}).isEmpty());
        Record local;
        local.at.section="DEPENDENCIES";
        local.fields["@id"].value="T1";
        local.fields["@arrow"].value="->";
        local.fields["@to"].value="T3";
        QVERIFY(doc.insertRecord(local).isEmpty());
        QVERIFY(doc.save().isEmpty());
        QVERIFY(doc.open(file.fileName()).isEmpty());
        const auto bytes=doc.bytes();
        const auto rev=doc.revision();
        QVERIFY(!doc.split(2,{{2,60}}).isEmpty());
        QCOMPARE(doc.bytes(),bytes);
        QCOMPARE(doc.revision(),rev);
        QVERIFY(!doc.undo());
        QVERIFY(doc.split(2,{{2,60}},ProjectDocument::SplitPolicy::AddOnly).isEmpty());
        QCOMPARE(doc.snapshot()->model.dependencies.size(),1);
        QCOMPARE(doc.snapshot()->model.dependencies.first().successor,3);
        QVERIFY(doc.bytes().startsWith("\xef\xbb\xbf"));
        QVERIFY(doc.bytes().contains("# local FS\r\n"));
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),bytes);
    }
    void splitSupplementConflict(){
        QTemporaryDir dir;
        QFile file(dir.filePath("split-conflict.pfl"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(header+R"(
[RESOURCES]
S1 type=workface name="东"
S2 type=workface name="西"
S3 type=workface name="南"
[TASKS]
T1 name="前" duration=1h
T2 name="拆"
T3 name="后" duration=1h
T5 name="拆" parent=T2 duration=1h
T6 name="拆" parent=T2 duration=1h
[REQUIREMENTS]
T5 S1
T6 S2
[DEPENDENCIES]
T1 -> T5 lag_days=1 calendar=calendar_day category=process source=manual
T1 -> T6 lag_days=2 calendar=calendar_day category=process source=manual
T5 -> T3 lag_days=0 calendar=calendar_day category=process source=manual
T6 -> T3 lag_days=0 calendar=calendar_day category=process source=manual
)");
        file.close();
        ProjectDocument doc;
        auto openErrors=doc.open(file.fileName());
        QVERIFY2(openErrors.isEmpty(),qPrintable(openErrors.isEmpty()?"":openErrors.first().message));
        auto before=doc.bytes();
        auto rev=doc.revision();
        auto errors=doc.split(2,{{3,60}},ProjectDocument::SplitPolicy::CopyCommon);
        QVERIFY(!errors.isEmpty());
        QVERIFY(errors.first().message.contains("整体继承"));
        QCOMPARE(doc.bytes(),before);
        QCOMPARE(doc.revision(),rev);
        // Explicit add-only policy adds the workface without guessing external relations.
        auto addErrors=doc.split(2,{{3,60}},ProjectDocument::SplitPolicy::AddOnly);
        QVERIFY2(addErrors.isEmpty(),qPrintable(addErrors.isEmpty()?"":addErrors.first().message));
        auto supplemented=doc.snapshot();
        QCOMPARE(doc.taskDescendants(2).size(),3);
        int newId=0;
        for(const auto &a:supplemented->model.tasks)if(a.parentId==2 && a.requirements.first().resourceId==3)newId=a.id;
        QVERIFY(newId);
        for(const auto &d:supplemented->model.dependencies)QVERIFY(d.predecessor!=newId && d.successor!=newId);
        QCOMPARE(supplemented->model.dependencies.size(),4);
    }
#ifdef Q_OS_WIN
    void transientWindowsSharingViolation(){
        QTemporaryDir dir;
        auto path=dir.filePath("sharing.pfl");
        QVERIFY(ProjectDocument::writeNewFile(path,header).empty());
        ProjectDocument doc;
        QVERIFY(doc.open(path).empty());
        QVERIFY(doc.addTask(1,"施工").empty());
        const auto edited=doc.bytes();
        // Allow readers, but prevent atomic replacement until the handle closes.
        auto hold=[&]{
            return CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()),GENERIC_READ,
                               FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
        };
        auto handle=hold();
        QVERIFY(handle!=INVALID_HANDLE_VALUE);
        std::thread release([handle]{QThread::msleep(60);CloseHandle(handle);});
        const auto errors=doc.save();
        release.join();
        QVERIFY2(errors.empty(),qPrintable(errors.empty()?QString():errors.first().message));
        QVERIFY(doc.open(path).empty());
        QCOMPARE(doc.bytes(),edited);
        QVERIFY(doc.undoDepth()==0);
        QVERIFY(doc.addTask(2,"检查").empty());
        handle=hold();
        QVERIFY(handle!=INVALID_HANDLE_VALUE);
        const auto blocked=doc.save();
        CloseHandle(handle);
        QVERIFY(!blocked.empty());
        QVERIFY(doc.dirty());
        QCOMPARE(doc.savedBytes(),edited);
        QVERIFY(!doc.changedOnDisk());
        QFile external(path);
        QVERIFY(external.open(QIODevice::Append));
        QCOMPARE(external.write("# external\n"),11);
        external.close();
        QVERIFY(!doc.save().empty());
        QVERIFY(doc.open(path).empty());
        QCOMPARE(doc.bytes(),edited+"# external\n");
    }
#endif
    void partialCannotReplaceBaseline(){
        QTemporaryDir dir;
        auto file=dir.filePath("baseline.pfl");
        auto body=header+R"(
[TASKS]
T1 name="施工" duration=1h crew_required=false
T2 name="缺班组" duration=8h crew_required=true
[PREVIOUS_PLAN]
T2 start=2026-12-07T08:00 finish=2026-12-07T17:00
)";
        QVERIFY(ProjectDocument::writeNewFile(file,body).empty());
        ProjectDocument doc;
        QVERIFY(doc.open(file).empty());
        auto input=*doc.snapshot();
        auto partial=solve(input);
        QCOMPARE(partial.status,ScheduleStatus::Partial);
        QStringList preview;
        QVERIFY(!doc.approve(partial).empty());
        QVERIFY(!doc.importBaseline(doc.filePath(),input,partial,preview).empty());
        QCOMPARE(doc.bytes(),body);
        QVERIFY(doc.save().empty());
        QVERIFY(doc.open(file).empty());
        QCOMPARE(doc.bytes(),body);
    }
    void templateEventStatus(){
        auto body=header+R"(
[PROCESSES]
1 name="交接"
[WORK_STEPS]
1 process=1 name="验收" type=milestone status=)";
        for(auto status:{"derived","pending"})QVERIFY(parse(body+status).input);
        for(auto status:{"planned","occurred"})QVERIFY(!parse(body+status).input);
    }
    void ambiguousWorkface(){
        auto parsed=parse(header+R"(
[PROCESSES]
1 name="主体"
2 name="收尾"
[PROCESS_LINKS]
1 from=1 to=2
[RESOURCES]
S1 type=workface name="作业面"
[TASKS]
T1 name="甲" process=1
T2 name="乙" process=1
T3 name="丙" process=2
[REQUIREMENTS]
T1 S1
T2 S1
T3 S1
)");
        QVERIFY(!parsed.input);
        QCOMPARE(parsed.diagnostics.first().at.section,QString("PROCESS_LINKS"));
        QVERIFY(parsed.diagnostics.first().message.contains("S1"));
    }
    void parallelHandoff(){
        auto raw=header+R"(
[PROCESSES]
1 name="主体"
2 name="收尾"
[PROCESS_LINKS]
1 from=1 to=2
[TASKS]
T1 name="A" process=1 instance=T1 earliest=2026-12-09T08:00
T2 name="钢筋" parent=T1 process=1 instance=T1 duration=8h crew_required=false sort_order=2
T3 name="模板" parent=T1 process=1 instance=T1 duration=1h crew_required=false earliest=2026-12-10T08:00
T4 name="B" process=2 instance=T4
T5 name="一" parent=T4 process=2 instance=T4 duration=1h crew_required=false
T6 name="二" parent=T4 process=2 instance=T4 duration=1h crew_required=false
)";
        auto grouped=parse(QByteArray(raw).replace(" instance=T1","").replace(" instance=T4",""));
        QVERIFY(grouped.input);
        QCOMPARE(grouped.input->model.dependencies.size(),4);
        auto handoff=parse(raw+R"(
[EVENTS]
EV7 name="交接" parent=T1 process=1 instance=T1 status=derived
[DEPENDENCIES]
T2 -> EV7
T3 -> EV7
)");
        QVERIFY(handoff.input);
        QCOMPARE(handoff.input->model.dependencies.size(),4);
        for(const auto &edge:handoff.input->model.dependencies)
            if(edge.successor==5 || edge.successor==6)QCOMPARE(edge.predecessor,7);
        QVERIFY(!parse(raw+"[DEPENDENCIES]\nT6 -> T2\n").input);
        for(auto bytes:{raw,QByteArray(raw).replace("sort_order=2","sort_order=-1")}){
            auto parsed=parse(bytes);
            QVERIFY(parsed.input);
            const auto &m=parsed.input->model;
            QCOMPARE(m.dependencies.size(),4);
            auto result=SchedulingEngine::calculate(m,parsed.input->options);
            QCOMPARE(result.status,ScheduleStatus::Feasible);
            QCOMPARE(result.dates[2].start.date(),QDate(2026,12,9));
            QCOMPARE(result.dates[3].start.date(),QDate(2026,12,10));
            for(int i:{2,3})for(int j:{5,6})QVERIFY(result.dates[i].finish<=result.dates[j].start);
        }
    }
    void detachProcessKeepsEffectiveEdges(){
        QTemporaryDir dir;
        QFile file(dir.filePath("process.pfl"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(header+R"(
[RESOURCES]
C1 name="班组" type=crew skills=杂工
[PROCESSES]
1 name="主体"
2 name="收尾"
[WORK_STEPS]
1 process=1 name="钢筋"
2 process=1 name="模板"
3 process=2 name="验收"
[STEP_LINKS]
1 from=1 to=2 lag_days=2 calendar=workday category=inspection
[PROCESS_LINKS]
1 from=1 to=2 lag_days=1 calendar=calendar_day category=handover
[TASKS]
T1 name="主体" process=1 instance=T1
T2 name="钢筋" parent=T1 process=1 step=1 instance=T1 duration=1h crew_required=false
T3 name="模板" parent=T1 process=1 step=2 instance=T1 duration=1h crew_required=false
T10 name="主体二" process=1 instance=T10
T11 name="钢筋二" parent=T10 process=1 step=1 instance=T10 duration=1h crew_required=false
T12 name="模板二" parent=T10 process=1 step=2 instance=T10 duration=1h crew_required=false
T4 name="收尾" process=2 instance=T4
T5 name="验收" parent=T4 process=2 step=3 instance=T4 duration=1h crew_required=false
[ACTUALS]
T2 status=completed start=2026-10-01T08:00 finish=2026-10-01T09:00
)");
        file.close();
        ProjectDocument doc;
        auto openErrors=doc.open(file.fileName());
        QVERIFY2(openErrors.isEmpty(),qPrintable(openErrors.isEmpty()?"":openErrors.first().message));
        auto raw=doc.bytes();
        auto before=doc.snapshot();
        QCOMPARE(before->model.dependencies.size(),3);
        QMap<QPair<int,int>,Dependency> beforeDeps;
        for(const auto &d:before->model.dependencies)beforeDeps[{d.predecessor,d.successor}]=d;
        verifyFsDates(*before);
        const auto firstRule=beforeDeps[{2,3}];
        const auto secondRule=beforeDeps[{11,12}];
        const auto crossRule=beforeDeps[{3,5}];
        QCOMPARE(firstRule.sourceType,QString("work_template"));
        QCOMPARE(secondRule.sourceType,QString("work_template"));
        QCOMPARE(crossRule.sourceType,QString("process_template"));
        {
            auto revision=doc.revision();
            const auto bytes=doc.bytes();
            auto errors=doc.refine(11,{{"甲",120},{"乙",360}},false);
            QVERIFY(!errors.empty());QVERIFY(errors.first().message.contains("work_template"));
            QCOMPARE(doc.bytes(),bytes);QCOMPARE(doc.revision(),revision);
        }
        // Deleting process 2 removes the cross-process rule but keeps remaining step rules.
        auto plan=doc.planDetachProcess(2,true);
        QVERIFY2(plan.diagnostics.isEmpty(),qPrintable(plan.diagnostics.isEmpty()?"":plan.diagnostics.first().message));
        QCOMPARE(plan.disappearedEdges.size(),1);
        QCOMPARE(plan.solidifiedEdges.size(),1);
        auto rev=doc.revision();
        auto applyErrors=doc.applyChanges(rev,plan.changes);
        QVERIFY2(applyErrors.isEmpty(),qPrintable(applyErrors.isEmpty()?"":applyErrors.first().message));
        auto after=doc.snapshot();
        QCOMPARE(after->model.dependencies.size(),3);
        QMap<QPair<int,int>,Dependency> afterDeps;
        for(const auto &d:after->model.dependencies)afterDeps[{d.predecessor,d.successor}]=d;
        QVERIFY(afterDeps.contains({2,3}));
        QVERIFY(afterDeps.value({2,3}).workTemplateStepRelationId.has_value());
        QVERIFY(afterDeps.contains({11,12}));
        QVERIFY(afterDeps.value({11,12}).workTemplateStepRelationId.has_value());
        QVERIFY(afterDeps.contains({3,5}));
        const auto solidified=afterDeps[{3,5}];
        QCOMPARE(solidified.sourceType,QString("manual"));
        QVERIFY(!solidified.templateRelationId.has_value());
        QCOMPARE(solidified.lagDays,1.0);
        QCOMPARE(solidified.calendar,LagCalendar::CalendarDay);
        QCOMPARE(solidified.category,QString("handover"));
        QVERIFY(!after->catalog.processes.contains(2));
        for(const auto &a:after->model.tasks)QVERIFY(a.processTemplateId.value_or(0)!=2);
        bool actualKept=false;
        for(const auto &a:after->model.tasks)if(a.id==2)actualKept=(a.execution.status==ExecutionStatus::Completed);
        QVERIFY(actualKept);
        // Persisted bytes roundtrip to the same effective constraint.
        QVERIFY(doc.save().isEmpty());
        ProjectDocument reopened;
        QVERIFY(reopened.open(file.fileName()).isEmpty());
        auto reopenedInput=reopened.snapshot();
        QCOMPARE(reopenedInput->model.dependencies.size(),3);
        verifyFsDates(*reopenedInput);
        for(const auto &d:reopenedInput->model.dependencies)QVERIFY(afterDeps.contains({d.predecessor,d.successor}));
        // Undo/redo restore both rule-derived and solidified states.
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),raw);
        QCOMPARE(doc.snapshot()->model.dependencies.size(),3);
        QVERIFY(doc.snapshot()->model.dependencies.first().templateRelationId.has_value() ||
                doc.snapshot()->model.dependencies.first().workTemplateStepRelationId.has_value());
        QVERIFY(doc.redo());
        QVERIFY(doc.snapshot()->catalog.processes.isEmpty() || !doc.snapshot()->catalog.processes.contains(2));
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),raw);
        // Deleting process 1 solidifies all effective generated relations.
        auto plan1=doc.planDetachProcess(1,true);
        QVERIFY2(plan1.diagnostics.isEmpty(),qPrintable(plan1.diagnostics.isEmpty()?"":plan1.diagnostics.first().message));
        QCOMPARE(plan1.disappearedEdges.size(),3);
        QCOMPARE(plan1.solidifiedEdges.size(),3);
        QVERIFY(doc.applyChanges(doc.revision(),plan1.changes).isEmpty());
        auto simplified=doc.snapshot();
        QCOMPARE(simplified->model.dependencies.size(),3);
        verifyFsDates(*simplified);
        for(const auto &d:simplified->model.dependencies){
            QCOMPARE(d.sourceType,QString("manual"));
            QVERIFY(!d.templateRelationId && !d.workTemplateStepRelationId);
        }
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),raw);
        // Explicit edge wins and prevents duplicate solidification.
        QFile overrideFile(dir.filePath("override.pfl"));
        QVERIFY(overrideFile.open(QIODevice::WriteOnly));
        QByteArray withOverride=raw+QByteArray("[DEPENDENCIES]\nT2 -> T3 lag_days=5 calendar=calendar_day category=legal source=manual\n");
        overrideFile.write(withOverride);
        overrideFile.close();
        ProjectDocument overridden;
        auto overrideErrors=overridden.open(overrideFile.fileName());
        QVERIFY2(overrideErrors.isEmpty(),qPrintable(overrideErrors.isEmpty()?"":overrideErrors.first().message));
        auto overridePlan=overridden.planDetachProcess(1,true);
        QVERIFY2(overridePlan.diagnostics.isEmpty(),qPrintable(overridePlan.diagnostics.isEmpty()?"":overridePlan.diagnostics.first().message));
        QCOMPARE(overridePlan.solidifiedEdges.size(),2);
        QVERIFY(overridden.applyChanges(overridden.revision(),overridePlan.changes).isEmpty());
        auto overrideAfter=overridden.snapshot();
        int explicitCount=0;
        for(const auto &d:overrideAfter->model.dependencies)if(d.predecessor==2 && d.successor==3){
            ++explicitCount;
            QCOMPARE(d.lagDays,5.0);
            QCOMPARE(d.sourceType,QString("manual"));
        }
        QCOMPARE(explicitCount,1);
        QCOMPARE(overrideAfter->model.dependencies.size(),3);
        // Destructive mode simply drops the derived relations.
        const QString destructivePath=dir.filePath("destructive.pfl");
        QFile destructiveFile(destructivePath);
        QVERIFY(destructiveFile.open(QIODevice::WriteOnly));
        destructiveFile.write(raw);
        destructiveFile.close();
        ProjectDocument destructive;
        QVERIFY(destructive.open(destructivePath).isEmpty());
        auto dropPlan=destructive.planDetachProcess(1,false);
        QVERIFY(dropPlan.diagnostics.isEmpty());
        QCOMPARE(dropPlan.disappearedEdges.size(),3);
        QVERIFY(dropPlan.solidifiedEdges.isEmpty());
        QVERIFY(destructive.applyChanges(destructive.revision(),dropPlan.changes).isEmpty());
        QVERIFY(!destructive.snapshot()->catalog.processes.contains(1));
        QVERIFY(destructive.snapshot()->model.dependencies.isEmpty());
    }
    void invalid(){
        for(QByteArray tail:QList<QByteArray>{
            "unknown=false","objective=fast","start=2026-01-01T00:00","name=\"\\r\"","name=\"x",
            "crew_max_daily_hours=NaN","crew_max_daily_hours=1e500","data_date=2026-02-29",
            "[TASKS]\nT01 name=\"x\"","[TASKS]\nT1 name=\"x\" duration=1d","[TASKS]\nT1 name=\"x\" priority=9999999999999",
            "[TASKS]\nT1 name=\"x\" parent=T1","[TASKS]\nT1 name=\"a\" name=\"b\"","[TASKS]\nT1 name=\"x\"\n[EVENTS]\nEV1 name=\"x\"",
            "[TASKS]\nT1 name=\"a\"\nT2 name=\"b\"\n[DEPENDENCIES]\nT1 -> T2\nT2 -> T1",
            "[TASKS]\nT1 name=\"a\"\n[ACTUALS]\nT1 status=unknown start=2026-10-01T08:00",
            "[TASKS]\nT1 name=\"a\" mode=quantity unit=t productivity=0 quantity=4",
            "[RESOURCES]\nS1 name=\"x\" type=crew","[TASKS]\nT1 name=\"x\" earliest=2026-10-01T08:00Z",
            "[EVENTS]\nEV1 name=\"a\" status=pending time=2026-01-01T00:00",
            "[TASKS]\nT1 name=\"a\"\n[DEPENDENCIES]\nT1 -> EV1 lag_days=-1",
            QByteArray(65537,'#'),QByteArray(2,'\0'),QByteArray(1,'\xff')}){
            auto r=parse(header+tail);QVERIFY2(!r.input && !r.diagnostics.isEmpty(),tail.constData());
        }
        QVERIFY(!parse("[FORMAT]\n[PROJECT]\nstart=2026-01-01T08:00").input);
        QVERIFY(!parse("[FORMAT]\nversion=2").input);
        auto r=parse(header+"[TASKS]\n  T1 name=\"x\" duration=inf\nT2 name=\"x\" priority=false","x");
        QCOMPARE(r.diagnostics.size(),2);
        QCOMPARE(r.diagnostics.first().at.line,6);QCOMPARE(r.diagnostics.first().at.column,24);
        QCOMPARE(r.diagnostics.last().at.line,7);
        auto bad=parse(sample("invalid"));QCOMPARE(bad.diagnostics.first().code,"PFL300");
        QCOMPARE(bad.diagnostics.first().at.column,7);
    }
    void roundtrip(){
        for(auto file:{"minimal","construction","blocked","coverage"}){
            auto bytes=sample(file).replace("\r\n","\n");
            auto p=parse("\xef\xbb\xbf"+bytes.replace("\n","\r\n"));
            QVERIFY2(p.input,p.diagnostics.isEmpty()?"":qPrintable(p.diagnostics.first().message));
            auto &i=*p.input;
            auto normalized=encode(i);
            QVERIFY(normalized.endsWith('\n') && !normalized.contains('\r'));
            auto again=parse(normalized);QVERIFY(again.input);
            sameInput(i,*again.input);
            QCOMPARE(encode(*again.input),normalized);
            auto solve=[](auto &v){return businessResult(report(v,SchedulingEngine::calculate(v.model,v.options)));};
            auto first=solve(i);QCOMPARE(solve(*again.input),first);QCOMPARE(solve(i),first);
        }
    }
    void eventCalendar(){
        auto p=parse(header+"[EVENTS]\nEV3 name=\"派生\" calendar=elapsed earliest=2026-10-04T12:34:56.001");
        QVERIFY(p.input);
        auto &i=*p.input;
        auto result=SchedulingEngine::calculate(i.model,i.options);
        QCOMPARE(result.forecast[3].start,civil(QDate(2026,10,4),QTime(12,34,56,1)));
        auto again=parse(encode(i));QVERIFY(again.input);sameInput(i,*again.input);
    }
    void directModel(){
        Input direct;direct.options.crewMaxDailyHours=8;
        direct.model.availableResources.emplace();
        direct.model.projectStart=civil(QDate(2026,12,1),QTime(8,0));
        Activity a;a.name="养护";a.durationMinutes=120;a.type=ActivityType::Waiting;
        a.id=1;a.calendar=CalendarType::Elapsed;
        direct.model.tasks.append(a);
        auto p=parse(sample("minimal"));QVERIFY(p.input);
        sameInput(direct,*p.input);
        QCOMPARE(encode(direct),encode(*p.input));
        auto result=SchedulingEngine::calculate(direct.model,direct.options);
        QCOMPARE(businessResult(report(direct,result)),businessResult(report(*p.input,SchedulingEngine::calculate(p.input->model,p.input->options))));
    }
    void history(){
        auto p=parse(header+"[RESOURCES]\nC1 type=crew name=\"A\" skills=杂工\nC2 type=crew name=\"B\" skills=杂工\n"
            "[TASKS]\nT1 name=\"x\"\n[PREVIOUS_PLAN]\nT1 crew=C2 start=2026-09-01T08:00 finish=2026-09-01T17:00");
        QVERIFY(p.input);
        auto round=parse(encode(*p.input));QVERIFY(round.input);
        auto result=SchedulingEngine::calculate(round.input->model,round.input->options);
        QCOMPARE(result.crewAssignments[1],2);
        QVERIFY(result.actuals.isEmpty());
        QCOMPARE(result.forecast[1].start,round.input->model.projectStart);
    }
    void editTaskProduction(){
        QTemporaryDir dir;
        QFile f(dir.filePath("workload.pfl"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(header+"[TRADES]\nname=\"钢筋工\" color=\"#8B5A2B\" sort_order=1\n"
            "[PROCESSES]\n1 name=\"钢筋绑扎\" trade=\"钢筋工\"\n"
            "[RESOURCES]\nC1 type=crew name=\"钢筋班\" skills=钢筋工 capacity=1\n"
            "[TASKS]\nT1 name=\"A区钢筋绑扎\" process=1 trade=\"钢筋工\"\n");
        f.close();
        ProjectDocument doc;
        QVERIFY(doc.open(f.fileName()).isEmpty());
        auto before=doc.bytes();
        auto taskLine=[&]{
            for(const auto &line:doc.bytes().split('\n'))if(line.startsWith("T1 "))return line;
            return QByteArray();
        };
        auto task=doc.snapshot()->model.tasks.first();
        task.production.mode=DurationMode::QuantityDriven;
        task.production.quantity=12;
        task.production.unit="t";
        task.production.unitsPerCrewHour=1.5;
        task.production.efficiency=1;
        task.crewRequired=true;
        task.independentCrew=false;
        task.crewOccupancy=OccupancyMode::FullActivitySpan;
        auto errors=doc.editTask(task,{},false,false,true);
        QVERIFY2(errors.isEmpty(),qPrintable(errors.isEmpty()?QString():errors.first().message));
        QVERIFY(taskLine().contains("mode=quantity"));
        QVERIFY(taskLine().contains("quantity=12"));
        QVERIFY(taskLine().contains("unit=\"t\""));
        QVERIFY(taskLine().contains("productivity=1.5"));
        QVERIFY(taskLine().contains("crew_occupancy=full"));
        QVERIFY(taskLine().contains("crew_required=true"));
        const auto edited=doc.snapshot()->model.tasks.first();
        QCOMPARE(edited.production.mode,DurationMode::QuantityDriven);
        QCOMPARE(edited.production.quantity,12.0);
        QCOMPARE(edited.production.unit,QString("t"));
        QCOMPARE(edited.production.unitsPerCrewHour,1.5);
        QCOMPARE(edited.production.efficiency,1.0);
        QCOMPARE(edited.crewOccupancy,OccupancyMode::FullActivitySpan);
        QCOMPARE(forecastMinutes(edited).value(),480);
        const auto &standard=doc.snapshot()->catalog.standards.value(1);
        QCOMPARE(standard.unitsPerCrewHour,1.5);
        QCOMPARE(standard.unit,QString("t"));
        QCOMPARE(standard.efficiency,1.0);
        // 只改工程量与效率，其余字段和工序标准保持不动
        auto changed=edited;
        changed.production.quantity=24;changed.production.efficiency=0.5;
        QVERIFY(doc.editTask(changed,{},false,false,false).isEmpty());
        QVERIFY(taskLine().contains("quantity=24"));
        QVERIFY(taskLine().contains("efficiency=0.5"));
        QCOMPARE(forecastMinutes(doc.snapshot()->model.tasks.first()).value(),1920);
        QCOMPARE(doc.snapshot()->catalog.standards.value(1).unitsPerCrewHour,1.5);
        // 切回固定工期：移除工程量相关字段，保留班组占用
        auto fixed=doc.snapshot()->model.tasks.first();
        fixed.production.mode=DurationMode::Fixed;fixed.crewOccupancy=OccupancyMode::ProductiveTime;
        QVERIFY(doc.editTask(fixed,{},false,false).isEmpty());
        QVERIFY(!taskLine().contains("mode="));
        QVERIFY(!taskLine().contains("quantity="));
        QVERIFY(!taskLine().contains("productivity="));
        QVERIFY(!taskLine().contains("crew_occupancy="));
        QCOMPARE(doc.snapshot()->model.tasks.first().production.mode,DurationMode::Fixed);
        // 工程量模式要求共享班组，独立班组会被拒绝
        auto invalid=doc.snapshot()->model.tasks.first();
        invalid.production.mode=DurationMode::QuantityDriven;invalid.production.quantity=5;
        invalid.production.unit="m";invalid.production.unitsPerCrewHour=1;invalid.production.efficiency=1;
        invalid.crewRequired=true;invalid.independentCrew=true;
        QVERIFY(!doc.editTask(invalid,{},false,false).isEmpty());
        QVERIFY(!taskLine().contains("mode=quantity"));
        QVERIFY(doc.undo());
        QVERIFY(taskLine().contains("mode=quantity"));
        QVERIFY(doc.undo());
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),before);
        // 新建任务直接以工程量驱动写入 PFL
        Activity created;
        created.id=2;created.name="B区钢筋绑扎";created.type=ActivityType::Construction;
        created.trade="钢筋工";created.durationMinutes=480;created.crewRequired=true;
        created.production.mode=DurationMode::QuantityDriven;
        created.production.quantity=6;created.production.unit="t";
        created.production.unitsPerCrewHour=1.5;created.production.efficiency=1;
        auto createdErrors=doc.editTask(created,{},false,false);
        QVERIFY2(createdErrors.isEmpty(),qPrintable(createdErrors.isEmpty()?QString():createdErrors.first().message));
        QByteArray added;
        for(const auto &line:doc.bytes().split('\n'))if(line.startsWith("T2 "))added=line;
        QVERIFY(added.contains("mode=quantity"));
        QVERIFY(added.contains("quantity=6"));
        QVERIFY(added.contains("unit=\"t\""));
        const auto tasks=doc.snapshot()->model.tasks;
        QCOMPARE(tasks.size(),2);
        QCOMPARE(tasks.last().production.quantity,6.0);
        QCOMPARE(forecastMinutes(tasks.last()).value(),240);
    }
    void model(){
        auto p=parse(sample("construction"));QVERIFY(p.input);
        auto &i=*p.input;const auto &a=i.model.tasks.first();
        QCOMPARE(a.id,101);QCOMPARE(a.production.quantity,60.);QCOMPARE(a.execution.completedQuantity.value(),30.);
        QCOMPARE(forecastMinutes(a).value(),1200);
        auto result=SchedulingEngine::calculate(i.model,i.options);
        QCOMPARE(result.status,ScheduleStatus::Feasible);
        QCOMPARE(result.reservations[101][301],30.);
        QCOMPARE(result.forecast[101].start,civil(QDate(2026,12,14),QTime(8,0)));
        auto unknown=parse(header+"pool=inferred crew_max_daily_hours=none\n[TASKS]\nT1 name=\"a\" crew_required=false\n[PREVIOUS_PLAN]\nT1 intervals=[]");
        QVERIFY(unknown.input);
        auto again=parse(encode(*unknown.input));QVERIFY(again.input);
        sameInput(*unknown.input,*again.input);
        auto &m=unknown.input->model;
        QVERIFY(!m.availableResources && !unknown.input->options.crewMaxDailyHours);
        QVERIFY(m.tasks.first().previousProductiveIntervals.has_value());
        QCOMPARE(m.tasks.first().execution.status,ExecutionStatus::Unknown);
        QVERIFY(!m.tasks.first().execution.actualStart.isValid());
        std::atomic_bool cancel=true;
        i.options.cancelRequested=&cancel;
        QCOMPARE(exitCode(SchedulingEngine::calculate(i.model,i.options).status),14);
    }

    void exactDecimalDurations(){
        auto duration=[&](QByteArray spec,bool natural=false){
            QByteArray raw=header+"[TASKS]\nT1 name=\"工期\" duration="+spec+(natural?" calendar=elapsed":"")+" crew_required=false\n";
            auto parsed=parse(raw);
            if(!parsed.input)return -1;
            return parsed.input->model.tasks.first().durationMinutes;
        };
        QCOMPARE(duration("2.05h"),123);
        QCOMPARE(duration("4.10h"),246);
        QCOMPARE(duration("4.15h"),249);
        QCOMPARE(duration("8.05h"),483);
        QCOMPARE(duration("2.05e0h"),123);
        QCOMPARE(duration("2.05E+0h"),123);
        QCOMPARE(duration("123min"),123);
        QCOMPARE(duration("2147483647min"),2147483647);
        QCOMPARE(duration("1d",true),1440);
        for(auto spec:{"0.01h","2147483648min","1d","0min","1x","1e999999h","1e-999999h",
                       "0.000000000000000000000000001h","99999999999999999999999999min","-1min"}){
            QCOMPARE(duration(spec),-1);
        }
        // Canonical output keeps the business duration after round-tripping.
        for(auto spec:{"2.05h","4.10h","8.05h"}){
            auto parsed=parse(header+"[TASKS]\nT1 name=\"工期\" duration="+QByteArray(spec)+" crew_required=false\n");
            QVERIFY(parsed.input);
            auto again=parse(encode(*parsed.input));
            QVERIFY(again.input);
            QCOMPARE(again.input->model.tasks.first().durationMinutes,parsed.input->model.tasks.first().durationMinutes);
        }
        // Construction method durations share the exact parser.
        QByteArray raw=header+"[TASKS]\nT1 name=\"浇筑\" crew_required=false independent_crew=false duration=8h\n"
            "[EXECUTION_MODES]\nXM1 task=T1 name=\"泵送\" duration=2.05h\nXM2 task=T1 name=\"塔吊\" duration=4.10h\n";
        auto modes=parse(raw);
        QVERIFY2(modes.input,!modes.diagnostics.isEmpty()?qPrintable(modes.diagnostics.first().message):"");
        const auto &methods=modes.input->model.tasks.first().methods;
        QCOMPARE(methods.value(1).duration.value(),123);
        QCOMPARE(methods.value(2).duration.value(),246);
        auto again=parse(encode(*modes.input));
        QVERIFY(again.input);
        QCOMPARE(again.input->model.tasks.first().methods.value(1).duration.value(),123);
        QCOMPARE(again.input->model.tasks.first().methods.value(2).duration.value(),246);
        auto bad=parse(raw.replace("4.10h","0.01h"));
        QVERIFY(!bad.input);
    }
    void inventoryOverflowRejectedAtParse(){
        QByteArray raw=header+
            "[TASKS]\nT1 name=\"甲\" duration=1h crew_required=false\nT2 name=\"乙\" duration=1h crew_required=false\n"
            "[MATERIALS]\nM1 name=\"砂\" unit=t opening=0 opening_at=2026-10-01T08:00\n"
            "[MATERIAL_DEMANDS]\nT1 M1 quantity=1e308 unit=t\nT2 M1 quantity=1e308 unit=t\n";
        auto p=parse(raw);
        QVERIFY(!p.input);
        QVERIFY(!p.diagnostics.isEmpty());
        QVERIFY(p.diagnostics.first().message.contains("累计"));
        QByteArray deliveries=header+
            "[TASKS]\nT1 name=\"甲\" duration=1h crew_required=false\n"
            "[MATERIALS]\nM1 name=\"砂\" unit=t opening=0 opening_at=2026-10-01T08:00\n"
            "[DELIVERIES]\nM1 quantity=1e308 unit=t status=received time=2026-10-01T08:00\n"
            "M1 quantity=1e308 unit=t status=received time=2026-10-01T08:00\n";
        auto d=parse(deliveries);
        QVERIFY(!d.input);
        QVERIFY(d.diagnostics.first().message.contains("累计"));
        // Individually large but safely aggregating quantities still parse.
        auto ok=parse(QByteArray(raw).replace("quantity=1e308","quantity=1e299"));
        QVERIFY(ok.input);
    }
    void saveRacePreservesExternalVersion(){
        QTemporaryDir dir;
        const QString path=dir.filePath("race.pfl");
        QByteArray original=header+"[TASKS]\nT1 name=\"甲\" duration=1h crew_required=false\n";
        QVERIFY(ProjectDocument::writeNewFile(path,original).empty());
        ProjectDocument first, second;
        QVERIFY(first.open(path).empty());
        QVERIFY(second.open(path).empty());
        QVERIFY(first.addTask(2,"甲改").empty());
        QVERIFY(second.addTask(3,"乙改").empty());
        QVERIFY(second.save().empty());
        const auto secondBytes=second.bytes();
        const auto firstLocal=first.bytes();
        auto conflict=first.save();
        QVERIFY(!conflict.empty());
        QVERIFY(conflict.first().message.contains("外部修改"));
        QCOMPARE(QFileInfo(path).size(),qint64(secondBytes.size()));
        QCOMPARE(first.bytes(),firstLocal);
        QVERIFY(first.dirty());
#ifndef Q_OS_WIN
        // Simulate a non-cooperating editor writing in place after the final disk check.
        ProjectDocument racing;
        QVERIFY(racing.open(path).empty());
        QVERIFY(racing.addTask(4,"本地修改").empty());
        const auto local=racing.bytes();
        const QByteArray external=header+"[TASKS]\nT1 name=\"外部版本\" duration=1h crew_required=false\n";
        bool ran=false,written=false;
        ProjectDocument::saveRaceHook=[&]{
            ran=true;
            QFile file(path);
            if(file.open(QIODevice::WriteOnly|QIODevice::Truncate) && file.write(external)==external.size() && file.flush())
                written=true;
            file.close();
        };
        auto errors=racing.save();
        ProjectDocument::saveRaceHook={};
        QVERIFY(ran && written);
        QVERIFY(!errors.empty());
        QVERIFY(errors.first().message.contains("外部修改"));
        QFile disk(path);QVERIFY(disk.open(QIODevice::ReadOnly));
        QCOMPARE(disk.readAll(),external);
        disk.close();
        QCOMPARE(racing.bytes(),local);
        QVERIFY(racing.dirty());
        const QString other=dir.filePath("local-copy.pfl");
        QVERIFY(racing.saveAs(other).empty());
        QFile saved(other);QVERIFY(saved.open(QIODevice::ReadOnly));QCOMPARE(saved.readAll(),local);
#endif
    }
    void saveDetectsAtomicExternalReplace(){
        SaveHookReset reset;
        QTemporaryDir dir;
        const QString path=dir.filePath("race.pfl");
        const QByteArray original=header+"[TASKS]\nT1 name=\"甲\" duration=1h crew_required=false\n";
        QVERIFY(ProjectDocument::writeNewFile(path,original).empty());
        ProjectDocument doc;
        QVERIFY(doc.open(path).empty());
        QVERIFY(doc.addTask(2,"本地修改").empty());
        const auto local=doc.bytes();
        const QByteArray external=header+"[TASKS]\nT1 name=\"外部版本\" duration=2h crew_required=false\n";
        bool ran=false,written=false;
        ProjectDocument::saveRaceHook=[&]{
            ran=true;
            QFile file(path);
            if(file.open(QIODevice::WriteOnly|QIODevice::Truncate) && file.write(external)==external.size() && file.flush())written=true;
            file.close();
        };
        auto errors=doc.save();
        QVERIFY(ran && written);
        QVERIFY(!errors.empty());
        QVERIFY(errors.first().message.contains("外部修改"));
        QCOMPARE(readRaw(path),external);
        QCOMPARE(doc.bytes(),local);
        QVERIFY(doc.dirty());
        QCOMPARE(doc.savedBytes(),original);
        QVERIFY(QDir(dir.path()).entryList(QStringList{"race.pfl.external-*.pfl"},QDir::Files).isEmpty());
        ProjectDocument::saveRaceHook={};
        // Atomic replacement with a new file that happens to have the old bytes must still abort.
        QTemporaryDir second;
        const QString identical=second.filePath("ident.pfl");
        QVERIFY(ProjectDocument::writeNewFile(identical,original).empty());
        ProjectDocument same;
        QVERIFY(same.open(identical).empty());
        QVERIFY(same.addTask(3,"本地二").empty());
        const auto sameLocal=same.bytes();
        bool replaced=false;
        ProjectDocument::saveRaceHook=[&]{
            QFile file(identical);
            if(!file.open(QIODevice::ReadOnly))return;
            const auto bytes=file.readAll();file.close();
            QVERIFY(QFile::remove(identical));
            replaced=atomicWrite(identical,bytes);
        };
        errors=same.save();
        QVERIFY(replaced);
        QVERIFY(!errors.empty());
        QVERIFY(errors.first().message.contains("外部"));
        QCOMPARE(readRaw(identical),original);
        QCOMPARE(same.bytes(),sameLocal);
        QVERIFY(same.dirty());
    }
#ifndef Q_OS_WIN
    void saveRaceInPlacePreservesCapturedVersion(){
        SaveHookReset reset;
        QTemporaryDir dir;
        const QString path=dir.filePath("race.pfl");
        const QByteArray original=header+"[TASKS]\nT1 name=\"甲\" duration=1h crew_required=false\n";
        QVERIFY(ProjectDocument::writeNewFile(path,original).empty());
        ProjectDocument doc;
        QVERIFY(doc.open(path).empty());
        QVERIFY(doc.addTask(2,"本地修改").empty());
        const auto local=doc.bytes();
        const QByteArray external=header+"[TASKS]\nT1 name=\"外部原位\" duration=2h crew_required=false\n";
        bool wrote=false;
        ProjectDocument::saveCommitHook=[&]{
            QFile file(path);
            if(file.open(QIODevice::WriteOnly|QIODevice::Truncate) && file.write(external)==external.size() && file.flush())wrote=true;
            file.close();
        };
        auto errors=doc.save();
        QVERIFY(wrote);
        QVERIFY(!errors.empty());
        QVERIFY(errors.first().message.contains("外部修改"));
        QVERIFY(errors.first().message.contains("独立副本"));
        QCOMPARE(readRaw(path),local);
        QCOMPARE(doc.bytes(),local);
        QVERIFY(doc.dirty());
        QCOMPARE(doc.savedBytes(),original);
        const auto entries=QDir(dir.path()).entryList(QStringList{"race.pfl.external-*.pfl"},QDir::Files);
        QCOMPARE(entries.size(),1);
        QCOMPARE(readRaw(dir.filePath(entries.first())),external);
        QVERIFY(errors.first().message.contains(entries.first()));
    }
    void saveRecoveryDoesNotOverwriteThirdVersion(){
        SaveHookReset reset;
        QTemporaryDir dir;
        const QString path=dir.filePath("race.pfl");
        const QByteArray original=header+"[TASKS]\nT1 name=\"甲\" duration=1h crew_required=false\n";
        QVERIFY(ProjectDocument::writeNewFile(path,original).empty());
        ProjectDocument doc;
        QVERIFY(doc.open(path).empty());
        QVERIFY(doc.addTask(2,"本地修改").empty());
        const auto local=doc.bytes();
        const QByteArray captured=header+"[TASKS]\nT1 name=\"捕获版本\" duration=2h crew_required=false\n";
        const QByteArray third=header+"[TASKS]\nT1 name=\"第三版本\" duration=3h crew_required=false\n";
        bool wrote=false,replaced=false;
        ProjectDocument::saveCommitHook=[&]{
            QFile file(path);
            if(file.open(QIODevice::WriteOnly|QIODevice::Truncate) && file.write(captured)==captured.size() && file.flush())wrote=true;
            file.close();
        };
        ProjectDocument::saveRecoveryHook=[&]{
            replaced=atomicWrite(path,third);
        };
        auto errors=doc.save();
        QVERIFY(wrote && replaced);
        QVERIFY(!errors.empty());
        QVERIFY(errors.first().message.contains("外部修改"));
        QCOMPARE(readRaw(path),third);
        QCOMPARE(doc.bytes(),local);
        QVERIFY(doc.dirty());
        QCOMPARE(doc.savedBytes(),original);
        const auto entries=QDir(dir.path()).entryList(QStringList{"race.pfl.external-*.pfl"},QDir::Files);
        QCOMPARE(entries.size(),1);
        QCOMPARE(readRaw(dir.filePath(entries.first())),captured);
    }
    void saveRecoveryFailureKeepsDirty(){
        SaveHookReset reset;
        QTemporaryDir dir;
        // Leave room for QSaveFile's short temp suffix but force the longer
        // recovery-copy name past the filesystem component limit.
        const QString path=dir.filePath(QString(220,'x')+".pfl");
        const QByteArray original=header+"[TASKS]\nT1 name=\"甲\" duration=1h crew_required=false\n";
        QVERIFY(ProjectDocument::writeNewFile(path,original).empty());
        ProjectDocument doc;
        QVERIFY(doc.open(path).empty());
        QVERIFY(doc.addTask(2,"本地修改").empty());
        const auto local=doc.bytes();
        const QByteArray external=header+"[TASKS]\nT1 name=\"外部原位\" duration=2h crew_required=false\n";
        bool wrote=false,attempted=false;
        ProjectDocument::saveCommitHook=[&]{
            QFile file(path);
            if(file.open(QIODevice::WriteOnly|QIODevice::Truncate) && file.write(external)==external.size() && file.flush())wrote=true;
            file.close();
        };
        ProjectDocument::saveRecoveryHook=[&]{attempted=true;};
        auto errors=doc.save();
        QVERIFY(wrote && attempted);
        QVERIFY(!errors.empty());
        QVERIFY(errors.first().message.contains("外部修改"));
        QVERIFY(errors.first().message.contains("恢复副本写入失败"));
        QCOMPARE(readRaw(path),local);
        QCOMPARE(doc.bytes(),local);
        QVERIFY(doc.dirty());
        QCOMPARE(doc.savedBytes(),original);
        QVERIFY(QDir(dir.path()).entryList(QDir::Files).size()==1);
    }
#endif
    void saveTargetDeletedOrRecreated(){
        SaveHookReset reset;
        auto prepare=[&](const QString &path,const QByteArray &original,ProjectDocument &doc,QByteArray &local){
            const bool ok=ProjectDocument::writeNewFile(path,original).empty() && doc.open(path).empty() && doc.addTask(2,"本地修改").empty();
            local=doc.bytes();
            return ok;
        };
        const QByteArray original=header+"[TASKS]\nT1 name=\"甲\" duration=1h crew_required=false\n";
        const QByteArray external=header+"[TASKS]\nT1 name=\"外部重建\" duration=2h crew_required=false\n";
        {
            QTemporaryDir dir;ProjectDocument doc;QByteArray local;
            const QString path=dir.filePath("delete.pfl");QVERIFY(prepare(path,original,doc,local));
            ProjectDocument::saveRaceHook=[&]{QFile::remove(path);};
            auto errors=doc.save();
            QVERIFY(!errors.empty());
            QVERIFY(errors.first().message.contains("外部"));
            QVERIFY(!QFileInfo::exists(path));
            QCOMPARE(doc.bytes(),local);QVERIFY(doc.dirty());QCOMPARE(doc.savedBytes(),original);
            ProjectDocument::saveRaceHook={};
        }
        {
            QTemporaryDir dir;ProjectDocument doc;QByteArray local;
            const QString path=dir.filePath("recreate.pfl");QVERIFY(prepare(path,original,doc,local));
            bool wrote=false;
            ProjectDocument::saveRaceHook=[&]{
                QFile::remove(path);
                QFile file(path);
                if(file.open(QIODevice::WriteOnly) && file.write(external)==external.size())wrote=true;
                file.close();
            };
            auto errors=doc.save();
            QVERIFY(wrote);
            QVERIFY(!errors.empty());
            QCOMPARE(readRaw(path),external);
            QCOMPARE(doc.bytes(),local);QVERIFY(doc.dirty());
            ProjectDocument::saveRaceHook={};
        }
        {
            QTemporaryDir dir;ProjectDocument doc;QByteArray local;
            const QString path=dir.filePath("same.pfl");QVERIFY(prepare(path,original,doc,local));
            bool wrote=false;
            ProjectDocument::saveRaceHook=[&]{
                QFile::remove(path);
                QFile file(path);
                if(file.open(QIODevice::WriteOnly) && file.write(original)==original.size())wrote=true;
                file.close();
            };
            auto errors=doc.save();
            QVERIFY(wrote);
            QVERIFY(!errors.empty());
            QVERIFY(errors.first().message.contains("外部"));
            QCOMPARE(readRaw(path),original);
            QCOMPARE(doc.bytes(),local);QVERIFY(doc.dirty());
            ProjectDocument::saveRaceHook={};
        }
#ifndef Q_OS_WIN
        {
            QTemporaryDir dir;ProjectDocument doc;QByteArray local;
            const QString path=dir.filePath("readonly.pfl");QVERIFY(prepare(path,original,doc,local));
            const auto originalPermissions=QFile::permissions(dir.path());
            const bool locked=QFile::setPermissions(dir.path(),QFileDevice::ReadOwner|QFileDevice::ExeOwner);
            auto errors=doc.save();
            const bool restored=QFile::setPermissions(dir.path(),originalPermissions);
            QVERIFY(locked && restored);
            QVERIFY(!errors.empty());
            QCOMPARE(readRaw(path),original);
            QCOMPARE(doc.bytes(),local);QVERIFY(doc.dirty());QCOMPARE(doc.savedBytes(),original);
        }
#endif
    }
    void saveCooperatingWritersSerialize(){
        SaveHookReset reset;
        QTemporaryDir dir;
        const QString path=dir.filePath("cooperate.pfl");
        const QByteArray original=header+"[TASKS]\nT1 name=\"甲\" duration=1h crew_required=false\n";
        QVERIFY(ProjectDocument::writeNewFile(path,original).empty());
        ProjectDocument first,second;
        QVERIFY(first.open(path).empty());
        QVERIFY(second.open(path).empty());
        QVERIFY(first.addTask(2,"甲改").empty());
        QVERIFY(second.addTask(3,"乙改").empty());
        const auto firstLocal=first.bytes(),secondLocal=second.bytes();
        QLockFile lock(path+".lock");
        QVERIFY(lock.tryLock());
        auto blocked=first.save();
        QVERIFY(!blocked.empty());
        QVERIFY(blocked.first().message.contains("正在保存"));
        QCOMPARE(readRaw(path),original);
        QVERIFY(first.dirty());
        lock.unlock();
        QVERIFY(first.save().empty());
        QVERIFY(!first.dirty());
        QCOMPARE(readRaw(path),firstLocal);
        auto conflict=second.save();
        QVERIFY(!conflict.empty());
        QVERIFY(conflict.first().message.contains("外部修改"));
        QCOMPARE(readRaw(path),firstLocal);
        QCOMPARE(second.bytes(),secondLocal);
        QVERIFY(second.dirty());
        const QString other=dir.filePath("second-copy.pfl");
        QVERIFY(second.saveAs(other).empty());
        QCOMPARE(readRaw(other),secondLocal);
    }
    void saveRacePlatformCoverage(){
#ifdef Q_OS_WIN
        QSKIP("Windows keeps no old-inode guard across QSaveFile replace; pre-commit content/identity checks are covered, commit-window residual is documented");
#else
        QVERIFY(true);
#endif
    }
    void summarySplitRejectsMethodOverrides(){
        QTemporaryDir dir;
        const QByteArray base=
            "[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"汇总\" duration=8h crew_required=false\n"
            "T2 name=\"子一\" parent=T1 duration=8h crew_required=false\n"
            "T3 name=\"子二\" parent=T1 duration=8h crew_required=false\n"
            "[EXECUTION_MODES]\nXM1 task=T2 name=\"泵送\" duration=6h\nXM2 task=T2 name=\"塔吊\"\n";
        QVector<QByteArray> variants{"", "[MODE_SELECTION]\nT2 policy=prefer method=XM2\n",
                                     "[MODE_SELECTION]\nT2 policy=locked method=XM1\n",
                                     "[PREVIOUS_PLAN]\nT2 method=XM1\n"};
        for(int i=0;i<variants.size();++i){
            ProjectDocument doc;
            const auto path=dir.filePath(QString("summary-methods-%1.pfl").arg(i));
            QVERIFY(ProjectDocument::writeNewFile(path,base+variants[i]).empty());
            QVERIFY(doc.open(path).empty());
            const auto info=doc.summaryInfo(1);
            QVERIFY(info.leaves.contains(2) && info.leaves.contains(3));
            QCOMPARE(info.minutes,960);
            QVERIFY(!info.canDistribute);
            const auto revision=doc.revision();const auto bytes=doc.bytes();
            const int depth=doc.undoDepth();
            auto summary=doc.snapshot()->model.tasks.first();
            summary.durationMinutes=360;
            const auto errors=doc.editTask(summary,{},false,true);
            QVERIFY(!errors.isEmpty());
            QVERIFY(errors.first().message.contains("施工方式"));
            QCOMPARE(doc.revision(),revision);QCOMPARE(doc.bytes(),bytes);QCOMPARE(doc.undoDepth(),depth);
            const auto tasks=doc.snapshot()->model.tasks;
            QCOMPARE(tasks[0].durationMinutes,480);
            QCOMPARE(tasks[1].durationMinutes,480);QCOMPARE(tasks[2].durationMinutes,480);
            QCOMPARE(tasks[1].methods.value(1).duration.value(),360);
            const auto result=solve(*doc.snapshot());
            QVERIFY(result.isComplete());
            const int method=result.methods.value(2);
            QVERIFY(method==1 || method==2);
            QCOMPARE(result.effectiveMethods.value(2).minutes,method==1?360:480);
            if(i==2){QCOMPARE(method,1);QCOMPARE(result.effectiveMethods.value(2).minutes,360);}
        }
        // Ordinary fixed-duration summaries still split with remainder and undo.
        {
            ProjectDocument doc;
            const auto path=dir.filePath("summary-plain.pfl");
            const QByteArray plain=
                "[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
                "T1 name=\"汇总\" duration=8h crew_required=false\n"
                "T2 name=\"子一\" parent=T1 duration=8h crew_required=false\n"
                "T3 name=\"子二\" parent=T1 duration=8h crew_required=false\n";
            QVERIFY(ProjectDocument::writeNewFile(path,plain).empty());
            QVERIFY(doc.open(path).empty());
            QVERIFY(doc.summaryInfo(1).canDistribute);
            auto summary=doc.snapshot()->model.tasks.first();
            summary.durationMinutes=601;
            const auto errors=doc.editTask(summary,{},false,true);
            QVERIFY2(errors.isEmpty(),errors.isEmpty()?QByteArray():errors.first().message.toUtf8());
            auto tasks=doc.snapshot()->model.tasks;
            QCOMPARE(tasks[1].durationMinutes,301);QCOMPARE(tasks[2].durationMinutes,300);
            QVERIFY(doc.undo());
            QCOMPARE(doc.snapshot()->model.tasks[1].durationMinutes,480);
            QVERIFY(doc.redo());
            QCOMPARE(doc.snapshot()->model.tasks[1].durationMinutes,301);
        }
    }
};
QTEST_GUILESS_MAIN(TextTests)
#include "text_tests.moc"
