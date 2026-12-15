#include "report_test.h"
#include "planforge/text/pfl.h"
#include "planforge/text/project_document.h"
#include <QtTest>
#include <tuple>
using namespace pf;
using namespace pf::text;
namespace {
QByteArray sample(QString file){
    QFile f(QString(EXAMPLES_DIR)+file+".pf");
    if(!f.open(QIODevice::ReadOnly))return {};
    return f.readAll();
}
QByteArray header="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-10-01T08:00\n";
}
// Compare input fields independently of the writer and of whether a particular
// scheduling candidate happens to exercise each option.
namespace {
auto resourceFields(const Resource &v){
    return std::tie(v.id,v.name,v.type,v.capacity,v.demand,v.enabled,v.skills,v.availabilityExceptions,
        v.activationEventId,v.deactivationEventId,v.availableFrom,v.availableUntil,v.isWorkface,v.notes,
        v.dailyCapacity,v.occupancy,v.phaseMinutes,v.releaseEventId);
}
auto activityFields(const Activity &a){
    const auto &x=a.execution;const auto &p=a.production;
    return std::tie(a.id,a.name,a.durationMinutes,a.parentId,a.calendar,a.type,a.eventStatus,a.eventTime,
        a.earliestStart,a.noisy,a.trade,a.notes,a.priority,a.sortOrder,a.spatialOccupancy,a.trafficReduction,
        a.crewRequired,a.previousDates,a.previousCrewId,a.previousProductiveIntervals,a.manualOrder,
        a.independentCrew,a.crewOccupancy,p.mode,p.quantity,p.unit,p.unitsPerCrewHour,p.efficiency,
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
        return std::tie(v.name,v.sourceDb,v.sourceRun,v.model.projectStart,c.sessions,c.exceptions,c.weekendWorking,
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
        return std::tie(d.predecessor,d.successor,d.lagDays,d.calendar,d.category,d.sourceType);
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
}
class TextTests:public QObject {
    Q_OBJECT
private slots:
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
        QVERIFY(!doc.editTask(summary,{3},false,true).isEmpty());
        QCOMPARE(doc.bytes(),beforeEdit);
        summary.durationMinutes=31;
        QVERIFY(doc.editTask(summary,{3},false,true).isEmpty());
        const auto edited=doc.snapshot()->model.tasks;
        QCOMPARE(edited[2].name,summary.name);
        QCOMPARE(edited[3].name,summary.name);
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
        auto imports=doc.copyProcesses(doc);
        QVERIFY(doc.applyChanges(doc.revision(),imports).isEmpty());
        QCOMPARE(doc.snapshot()->catalog.steps.size(),4);
        QCOMPARE(doc.snapshot()->catalog.steps[3].templateId,2);
        QCOMPARE(doc.snapshot()->catalog.stepLinks[2].predecessor,3);
        QCOMPARE(doc.snapshot()->model.tasks.size(),3);
        QVERIFY(doc.undo());
        auto detach=doc.detachProcess(1);
        QVERIFY(doc.applyChanges(doc.revision(),detach).isEmpty());
        QCOMPARE(doc.snapshot()->model.tasks.size(),3);
        QVERIFY(doc.snapshot()->model.dependencies.isEmpty());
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
        QVERIFY(doc.instantiate(1,false,"二层").isEmpty());
        QCOMPARE(doc.snapshot()->model.dependencies.size(),2);
        QVERIFY(doc.instantiate(1,true,"运输").isEmpty());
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
        QCOMPARE(restored.inputDigest,result.inputDigest);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,readResult(json.left(30),i,"工程"));
        auto edit=i;
        edit.catalog.trades.clear();
        QCOMPARE(fingerprint(edit),fingerprint(i));
        ++edit.options.maxIterations;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,readResult(json,edit,"工程"));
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
        QVERIFY(doc.setDuration(1,90).isEmpty());
        QVERIFY(doc.dirty());
        QCOMPARE(doc.bytes(),QByteArray(original).replace("2h","90min"));
        auto revision=doc.revision();
        QVERIFY(!doc.setDuration(1,0).isEmpty());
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
};
QTEST_GUILESS_MAIN(TextTests)
#include "text_tests.moc"
