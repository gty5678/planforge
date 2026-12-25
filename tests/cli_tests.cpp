#include "planforge/text/protocol.h"
#include "planforge/result_codec.h"
#include "report_test.h"
#include "planforge/text/project_document.h"
#include "planforge/text/pfl.h"
#include <QtTest>
#include <QProcess>
using namespace pf;
using namespace pf::text;

namespace {
QString sample(QString name){return QString(EXAMPLES_DIR)+name+".pfl";}
QByteArray bytes(QString path){QFile f(path);if(!f.open(QIODevice::ReadOnly))return {};return f.readAll();}
QString save(QString path,QByteArray body){
    QFile file(path);
    if(!file.open(QIODevice::WriteOnly) || file.write(body)!=body.size())return {};
    return path;
}
}
class CliTests:public QObject {
    Q_OBJECT
    QTemporaryDir dir;
    QString path(QString filename){return dir.filePath(filename);}
    QJsonObject call(QStringList arguments,int status=0){
        QProcess child;
        child.setWorkingDirectory(dir.path());
        child.start(CLI_PATH,arguments+QStringList{"--json"});
        if(!child.waitForFinished(30000)){QTest::qFail("CLI timeout",__FILE__,__LINE__);return {};}
        auto data=child.readAllStandardOutput(),error=child.readAllStandardError();
        auto doc=QJsonDocument::fromJson(data);
        if(!doc.isObject() || !error.isEmpty() || child.exitCode()!=status || child.exitStatus()!=QProcess::NormalExit)
            QTest::qFail((arguments.join(' ').toUtf8()+"\n"+data.left(600)+error).constData(),__FILE__,__LINE__);
        return businessResult(doc.object());
    }
private slots:
    void executionModes(){
        QVERIFY(call({"--capabilities"})["features"].toArray().contains("task_execution_modes_v1"));
        auto file=sample("07-task-modes");
        const auto report=call({"solve",file,"--result",path("methods.json")});
        QCOMPARE(report["tasks"][0]["method"].toString(),QString("XM2"));
        QCOMPARE(report["search"]["combinations"].toInt(),2);
        QCOMPARE(report["tasks"][0]["method_alternatives"][0]["state"].toString(),QString("later_project_finish"));
        QCOMPARE(report["objectives"]["forecast_finish"].toString(),QString("2026-12-07T17:00"));
        auto other=save(path("locked.pfl"),bytes(file).replace("policy=auto","policy=locked method=XM1"));
        const auto locked=call({"solve",other});
        QCOMPARE(locked["tasks"][0]["method"].toString(),QString("XM1"));
        QCOMPARE(locked["tasks"][0]["method_source"].toString(),QString("locked"));
        QCOMPARE(locked["objectives"]["forecast_finish"].toString(),QString("2026-12-08T10:00"));
        auto diff=call({"compare",file,other});
        QCOMPARE(diff["task_changes"][0]["changes"]["method"]["after"].toString(),QString("XM1"));
    }
    void auditCalendarAndEvents(){
        auto solve=[&](QByteArray body,int code=0){
            return call({"solve",save(path("audit.pfl"),body)},code);
        };
        const auto elapsed=bytes(QFINDTESTDATA("audit0.pfl"));
        const auto started=bytes(QFINDTESTDATA("audit1.pfl"));
        const auto planned=bytes(QFINDTESTDATA("audit2.pfl"));
        QVERIFY(!elapsed.isEmpty() && !started.isEmpty() && !planned.isEmpty());
        for(auto mode:{"productive","full","start phase_minutes=10","finish phase_minutes=10"}){
            auto input=QByteArray(elapsed).replace("productive",mode);
            const auto task=solve(input)["tasks"][0].toObject();
            QCOMPARE(task["forecast"]["start"].toString(),
                     QByteArray(mode).startsWith("finish")?"2026-12-07T23:10":"2026-12-08T00:00");
            QCOMPARE(task["occupancy"][0]["intervals"][0]["start"].toString(),"2026-12-08T00:00");
            QCOMPARE(task["occupancy"][0]["resource_id"].toString(),"E1");
        }
        auto midnight=QByteArray(elapsed).replace("calendar=elapsed","calendar=elapsed earliest=2026-12-07T23:00").replace("07 available","08 available");
        QCOMPARE(solve(midnight)["tasks"][0]["forecast"]["finish"].toString(),"2026-12-08T00:00");
        midnight.replace("60min","61min");
        QCOMPARE(solve(midnight)["tasks"][0]["forecast"]["start"].toString(),"2026-12-09T00:00");
        QCOMPARE(solve(midnight.left(midnight.indexOf("[REQUIREMENTS]")))["tasks"][0]["forecast"]["finish"].toString(),"2026-12-08T00:01");
        const auto task=solve(started)["tasks"][0].toObject();
        QCOMPARE(task["forecast"]["finish"].toString(),"2026-12-08T09:00");
        for(QJsonValue entry:task["occupancy"].toArray())QVERIFY(entry["intervals"].toArray().isEmpty());
        QCOMPARE(solve(QByteArray(started).replace("start phase_minutes=10","productive"))["tasks"][0]["forecast"]["finish"].toString(),"2026-12-09T09:00");
        auto partial=solve(planned,10);
        QCOMPARE(partial["status"].toString(),"partial");
        QCOMPARE(partial["tasks"][0]["forecast"]["finish"].toString(),"2026-12-07T09:00");
        QVERIFY(partial["tasks"][1]["forecast"].isNull());
        QCOMPARE(solve(QByteArray(planned).replace("T10:00","T09:00"))["status"].toString(),"feasible");
        auto parsed=parse(QByteArray(elapsed).replace("available=false","available=true"));
        auto closed=parse(elapsed);
        QVERIFY(parsed.input && closed.input);
        auto forged=SchedulingEngine::calculate(parsed.input->model,parsed.input->options);
        SchedulingEngine::validate(closed.input->model,closed.input->options,forged);
        QVERIFY(!forged.violations.empty());
    }
    void fieldCoverage(){
        const QByteArray input="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"等待供料\" duration=4h crew_required=false\nT2 name=\"缺货\" duration=1h crew_required=false\n"
            "T3 name=\"独立\" duration=1h crew_required=false\nT4 name=\"后继\" duration=1h crew_required=false\n"
            "[DEPENDENCIES]\nT2 -> T4\n[MATERIALS]\nM1 name=\"未关联\" unit=件 opening=0 opening_at=2026-12-07T08:00\n"
            "M2 name=\"到货\" unit=件 opening=0 opening_at=2026-12-07T08:00\nM3 name=\"缺货\" unit=件 opening=0 opening_at=2026-12-07T08:00\n"
            "M4 name=\"充足\" unit=件 opening=5 opening_at=2026-12-04T08:00\n"
            "[DELIVERIES]\nM2 quantity=2 unit=件 status=expected time=2026-12-08T08:00\n"
            "[MATERIAL_DEMANDS]\nT1 M2 quantity=2 unit=件\nT2 M3 quantity=2 unit=件\nT3 M4 quantity=1 unit=件\n";
        const auto r=call({"solve",save(path("scope.pfl"),input)},10);
        auto m=r["summary"]["scope"]["material"];
        QCOMPARE(m["objects"].toInt(),4);
        QCOMPARE(m["linked"].toInt(),3);
        QCOMPARE(m["binding"].toInt(),1);
        QCOMPARE(m["blocked"].toInt(),1);
        QCOMPARE(m["unused_ids"].toArray(),QJsonArray{"M1"});
        QCOMPARE(r["tasks"][0]["scope"]["material"].toString(),"binding");
        QCOMPARE(r["tasks"][1]["scope"]["material"].toString(),"blocked");
        QCOMPARE(r["tasks"][2]["scope"]["material"].toString(),"linked");
        QVERIFY(r["tasks"][1]["downstream"].toArray().contains("T4"));
        QVERIFY(r["summary"]["forecast_finish"].isNull());
    }
    void ratedAccessAndSoftBaseline(){
        QByteArray body=R"([FORMAT]
version=1
[PROJECT]
start=2026-12-07T08:00
[RESOURCES]
R1 type=access name="通道" capacity=1
[RESOURCE_CAPACITY]
R1 2026-12-07 capacity=2
[TASKS]
T1 name="施工" spatial=close duration=60min crew_required=false
T2 name="运输" type=logistics duration=60min crew_required=false
[REQUIREMENTS]
T1 R1
T2 R1
)";
        auto run=[&]{return call({"solve",save(path("rated.pfl"),body)});};
        const auto together=run();
        for(int i:{0,1})QCOMPARE(together["tasks"][i]["forecast"]["start"].toString(),"2026-12-07T08:00");
        body.replace("capacity=2","capacity=1");
        const auto apart=run();
        QVERIFY(apart["tasks"][0]["forecast"]["start"]!=apart["tasks"][1]["forecast"]["start"]);
        body.replace("capacity=1","capacity=2").replace("spatial=close","spatial=reduce traffic_reduction=1");
        QCOMPARE(run()["tasks"][1]["forecast"]["start"].toString(),"2026-12-07T08:00");
        body+="[PREVIOUS_PLAN]\nT1 start=2026-12-07T08:00 finish=2026-12-07T09:00\n"
              "[CALENDAR_EXCEPTIONS]\n2026-12-07 working=false\n";
        QCOMPARE(run()["tasks"][0]["forecast"]["start"].toString(),"2026-12-08T08:00");
    }
    void implicitClosure(){
        for(auto pool:{"explicit","inferred"}){
            QByteArray body="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\npool=";
            body+=pool;
            body+=R"(
[TASKS]
T1 name="甲" duration=1h crew_required=false
[RESOURCES]
S1 type=workface name="东"
[REQUIREMENTS]
T1 S1
[SPACE_STATE]
S1 closed=true at=2026-12-07T08:00
)";
            auto run=[&](int code){return call({"solve",save(path("closed.pfl"),body)},code);};
            const auto rules=run(10)["tasks"][0]["space_requirements"].toArray();
            QCOMPARE(rules.size(),1);
            QVERIFY(rules.first()["implicit"].toBool());
            body.replace("closed=true","closed=false");
            QCOMPARE(run(0)["tasks"][0]["space_requirements"].toArray(),rules);
            body+="[SPACE_CONDITIONS]\nT1 S1 closed=false\n";
            const auto explicitRules=run(0)["tasks"][0]["space_requirements"].toArray();
            QCOMPARE(explicitRules.size(),1);
            QVERIFY(!explicitRules.first()["implicit"].toBool());
        }
    }
    void spaceCapacityThenHandover(){
        QByteArray body="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"甲\" duration=4h crew_required=false\n[RESOURCES]\nS2 type=workface name=\"东\" capacity=1\n"
            "[REQUIREMENTS]\nT1 S2\n";
        auto run=[&](int code){return call({"solve",save(path("space.pfl"),body)},code);};
        QCOMPARE(run(0)["tasks"][0]["forecast"]["start"].toString(),"2026-12-07T08:00");
        body+="[SPACE_CONDITIONS]\nT1 S2 handed_over=true\n";
        QVERIFY(run(10)["tasks"][0]["pending"].toBool());
        body+="[EVENTS]\nEV3 name=\"移交\" status=planned time=2026-12-08T08:00\n[SPACE_EFFECTS]\nEV3 S2 handed_over=true\n";
        QCOMPARE(run(0)["tasks"][0]["forecast"]["start"].toString(),"2026-12-08T08:00");
        auto original=body;
        body+="[SPACE_STATE]\nS2 handed_over=false at=2026-12-08T08:00\n";
        QVERIFY(!run(10)["historical_conflicts"].toArray().isEmpty());
        body=original+"[SPACE_STATE]\nS2 handed_over=false at=2026-12-08T10:00\n";
        QVERIFY(run(10)["tasks"][0]["pending"].toBool());
    }
    void fieldInventory(){
        QByteArray input="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"甲\" duration=4h crew_required=false\nT2 name=\"乙\" duration=4h crew_required=false\n"
            "T3 name=\"独立\" duration=1h crew_required=false\nT4 name=\"检查\" duration=1h crew_required=false\n"
            "[DEPENDENCIES]\nT1 -> T4\n[MATERIALS]\nM1 name=\"件\" unit=件 opening=0 opening_at=2026-12-07T08:00\n"
            "[MATERIAL_DEMANDS]\nT1 M1 quantity=2 unit=件\nT2 M1 quantity=2 unit=件\n";
        for(QByteArray status:{"expected","received","pending"}){
            auto delivery="M1 quantity=2 unit=件 status="+status;
            if(status!="pending")delivery+=" time=2026-12-08T08:00";
            auto file=save(path("delivery.pfl"),input+"[DELIVERIES]\n"+delivery+"\n");
            const auto r=call({"solve",file},10);
            QVERIFY(r["summary"]["forecast_finish"].isNull());
            QVERIFY(r["tasks"][2]["forecast"].isObject());
            int count=0;
            for(auto t:r["tasks"].toArray())count+=int(t.toObject()["material_reservations"].toArray().size());
            QCOMPARE(count,status=="pending"?0:1);
            if(status=="pending")QCOMPARE(r["pending_task_ids"].toArray().size(),3);
        }
    }
    void fieldEstimate(){
        auto base=bytes(sample("progressive-04"));
        base.replace("[TASKS]","data_date=2026-12-08\n[TASKS]");
        base+="[ACTUALS]\nT1 status=in_progress start=2026-12-07T08:00 completed=80";
        for(int minutes:{1440,600,1440}){
            auto file=save(path("remaining.pfl"),base+(minutes==600?" remaining_minutes=600\n":"\n"));
            const auto result=call({"solve",file});
            QCOMPARE(result["tasks"][0]["forecast"]["remaining_minutes"].toInt(),minutes);
            QVERIFY(result["tasks"][0]["crew_id"].isNull());
        }
    }
    void fieldComparisonLimits(){
        const auto base=sample("progressive-05");
        for(auto reason:{"scope_changed","calendar_changed","missing_complete_finish"}){
            auto body=bytes(base);
            if(QString(reason)=="calendar_changed")body+="[CALENDAR_EXCEPTIONS]\n2026-12-08 working=false\n";
            else if(QString(reason)=="scope_changed")body.replace("[TASKS]","[TASKS]\nT3 name=\"新任务\" crew_required=false");
            else body+="[EVENTS]\nEV3 name=\"到场\" status=pending\n[DEPENDENCIES]\nEV3 -> T1\n";
            auto report=call({"compare",base,save(path("other.pfl"),body)});
            QVERIFY(report["comparison_limits"].toArray().contains(reason));
            QVERIFY(report["finish_delta_ms"].isNull());
        }
    }
    void progressiveField(){
        auto base=sample("progressive-05"),alt=sample("progressive-05-alt");
        const auto a=call({"solve",base});
        QCOMPARE(a,call({"solve",base}));
        QCOMPARE(a["summary"]["forecast_finish"].toString(),"2026-12-07T17:00");
        QCOMPARE(call({"solve",alt}).value("summary")["forecast_finish"].toString(),"2026-12-07T12:00");
        QCOMPARE(call({"compare",base,alt})["finish_delta_ms"].toInteger(),-18000000);
        const auto site=call({"solve",sample("04-site-constraints")});
        auto first=site["tasks"][0];
        QCOMPARE(first["forecast"]["start"].toString(),"2026-12-09T08:00");
        QCOMPARE(first["materials"][0]["remaining"].toInt(),2);
        QCOMPARE(first["driving_constraints"][0]["code"].toString(),"MATERIAL_READY");
        QCOMPARE(first["driving_constraints"][0]["material_id"].toString(),"M1");
        QCOMPARE(site["summary"]["activity_count"].toInt(),2);
        QCOMPARE(site["summary"]["event_count"].toInt(),2);
    }
    void progressiveActual(){
        QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\ndata_date=2026-12-08\n[TASKS]\n"
            "T1 name=\"甲\" duration=4h crew_required=false\nT2 name=\"乙\" duration=4h crew_required=false\n"
            "[DEPENDENCIES]\nT1 -> T2 source=manual\n[ACTUALS]\nT1 status=completed start=2026-12-07T09:00 finish=2026-12-07T15:00\n";
        auto file=save(path("done.pfl"),base);
        auto r=call({"solve",file});
        QCOMPARE(r["tasks"][0]["actual"]["finish"].toString(),"2026-12-07T15:00");
        QVERIFY(r["tasks"][0]["forecast"].isNull());
        QCOMPARE(r["tasks"][1]["forecast"]["start"].toString(),"2026-12-08T08:00");
        auto other=save(path("changed.pfl"),base.replace("15:00","16:00"));
        auto diff=call({"compare",file,other});
        QVERIFY(diff["finish_delta_ms"].isNull());
        QVERIFY(diff["comparison_limits"].toArray().contains("facts_changed"));
    }
    void refinedSchedule_data(){
        QTest::addColumn<bool>("serial");
        QTest::newRow("B08a")<<false;QTest::newRow("B08b")<<true;
    }
    void refinedSchedule(){
        QFETCH(bool,serial);
        QTemporaryDir temp;ProjectDocument doc;
        const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\nobjective=earliest\nresource_leveling=delay\n"
            "[TASKS]\nT1 name=\"施工\" duration=8h crew_required=false\nT2 name=\"检查\" duration=1h crew_required=false\n"
            "[DEPENDENCIES]\nT1 -> T2 source=manual\n";
        const auto file=save(temp.filePath("B08.pfl"),base);
        QVERIFY(doc.open(file).empty());
        QVERIFY(doc.refine(1,{{"甲",240},{"乙",240}},serial).empty());
        const auto after=doc.bytes();
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),base);QVERIFY(doc.redo());
        QVERIFY(doc.save().empty());QVERIFY(doc.open(file).empty());QCOMPARE(doc.bytes(),after);
        const auto input=doc.snapshot();
        QCOMPARE(input->model.dependencies.size(),2);
        for(const auto &edge:input->model.dependencies){
            QCOMPARE(edge.sourceType,"manual");QCOMPARE(edge.lagDays,0.);
            QVERIFY(edge.predecessor==3 || edge.predecessor==4);
            QCOMPARE(edge.successor,serial && edge.predecessor==3?4:2);
        }
        const auto report=call({"solve",file});
        const auto tasks=report["tasks"].toArray();
        QCOMPARE(tasks.at(0)["summary_span"]["finish"].toString(),serial?"2026-12-07T17:00":"2026-12-07T12:00");
        QCOMPARE(tasks.at(1)["forecast"]["start"].toString(),serial?"2026-12-08T08:00":"2026-12-07T13:00");
        QCOMPARE(tasks.at(1)["forecast"]["finish"].toString(),serial?"2026-12-08T09:00":"2026-12-07T14:00");
    }
    void independentBindings(){
        const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[RESOURCES]\n"
            "E1 type=equipment name=\"设备\"\nS2 type=workface name=\"场地\"\nC3 type=crew name=\"安装班\" skills=安装\n"
            "[TASKS]\nT1 name=\"施工\" trade=安装 duration=4h crew_required=true\nT2 name=\"检查\" duration=1h crew_required=false\n"
            "[DEPENDENCIES]\nT1 -> T2 source=manual\n[REQUIREMENTS]\n";
        for(int count:{3,2,1,0}){
            auto data=base;
            if(count==0)data.replace("crew_required=true","crew_required=false");
            if(count>=2)data+="T1 S2 occupancy=productive\n";
            if(count>=3)data+="T1 E1 occupancy=productive\n";
            const auto report=call({"solve",save(path("combo.pfl"),data)});
            const auto first=report["tasks"][0];
            QCOMPARE(first["bound_resource_ids"].toArray().size(),std::max(0,count-1));
            QCOMPARE(first["occupancy"].toArray().size(),count);
            QCOMPARE(first["crew_id"].isNull(),count==0);
            QCOMPARE(report["tasks"][1]["forecast"]["start"].toString(),"2026-12-07T13:00");
        }
    }
    void progressiveResources(){
        auto run=[&](QByteArray b,int code=0){return call({"solve",save(path("p1.pfl"),b)},code);};
        auto device=bytes(QString(EXAMPLES_DIR)+"progressive-03.pfl");
        QVERIFY(parse(device).input->model.dependencies.empty());
        for(int cap:{1,2,1}){
            const auto report=run(QByteArray(device).replace("capacity=1","capacity="+QByteArray::number(cap)));
            QCOMPARE(report.value("summary")["forecast_finish"].toString(),cap==1?"2026-12-07T17:00":"2026-12-07T12:00");
            auto a=report["tasks"][0]["forecast"],b=report["tasks"][1]["forecast"];
            if(cap==1)QVERIFY(a["finish"].toString()<=b["start"].toString() || b["finish"].toString()<=a["start"].toString());
        }
        QCOMPARE(run(device.left(device.indexOf("T2 E1"))).value("summary")["forecast_finish"].toString(),"2026-12-07T12:00");
        auto excessive=QByteArray(device).replace("T1 E1 demand=1","T1 E1 demand=2");
        run(excessive,11);
        run(excessive+"[RESOURCE_CAPACITY]\nE1 2026-12-08 capacity=1\n",11);
        run(QByteArray(device).replace("capacity=1","capacity=0"),11);
        run(QByteArray(device).replace("T1 E1","T1 E2"),4);
        QVERIFY(!parse(QByteArray(device).replace("T1 E1","T1 E2")).input);
        auto estimate=bytes(QString(EXAMPLES_DIR)+"progressive-04.pfl");
        for(auto e:{estimate,QByteArray(estimate).replace("efficiency=1","efficiency=0.8")}){
            const auto r=run(e);
            QCOMPARE(r.value("summary")["forecast_finish"].toString(),e==estimate?"2026-12-11T17:00":"2026-12-15T10:00");
            QCOMPARE(run(encode(*parse(e).input))["tasks"],r["tasks"]);
        }
    }
    void progressiveRoundtrip(){
        auto file=save(path("policies.pfl"),bytes(QString(EXAMPLES_DIR)+"../tests/fixtures/legacy-work.pfl")+
            "T2 name=\"普通\" crew_required=false independent_crew=false\n"
            "T3 name=\"独立\" crew_required=true independent_crew=true\n"
            "T4 name=\"共享\" crew_required=true independent_crew=false\n"
            "T5 name=\"旧独立\" crew_required=false independent_crew=true\n"
            "T6 name=\"物流\" type=logistics\n");
        ProjectDocument doc;QVERIFY(doc.open(file).empty());
        const auto input=doc.snapshot();
        for(auto task:input->model.tasks){
            task.name+="改";task.notes="备注";
            task.earliestStart=civil(QDate(2026,12,7),QTime(8,0));
            QVERIFY(doc.editTask(task,{}).empty());
        }
        QVERIFY(doc.save().empty());QVERIFY(doc.open(file).empty());
        for(auto line:doc.bytes().split('\n'))if(line.startsWith("T1 ") || line.startsWith("T6 ")){
            QVERIFY(!line.contains("crew_required"));QVERIFY(!line.contains("independent_crew"));
        }
        const auto normalized=save(path("normalized.pfl"),encode(*doc.snapshot()));
        for(const auto &project:{file,normalized}){
            const auto original=bytes(project);
            const auto result=call({"solve",project},10);
            QCOMPARE(result["pending_task_ids"].toArray(),(QJsonArray{"T1","T4","T6"}));
            QCOMPARE(result["summary"]["scheduled_leaf_count"].toInt(),3);
            QCOMPARE(bytes(project),original);
        }
    }
    void progressive(){
        const QString root=QString(EXAMPLES_DIR);
        const auto legacy=root+"../tests/fixtures/legacy-work.pfl";
        QCOMPARE(call({"validate",legacy})["status"].toString(),"valid");
        const auto pending=call({"solve",legacy},10);
        QVERIFY(pending["tasks"][0]["pending_reason"].toString().contains("杂工"));
        QCOMPARE(pending["search"]["attempt_conflicts"][0]["code"].toString(),"NO_SKILLED_CREW");
        const auto parallel=root+"progressive-00.pfl",chain=root+"progressive-01.pfl";
        const auto solve=[&](QByteArray body,int status=0){
            return call({"solve",save(path("scenario.pfl"),body)},status);
        };
        const auto base=bytes(parallel);
        const auto a=call({"solve",parallel});
        QCOMPARE(a["summary"]["pending_leaf_count"].toInt(),0);
        QCOMPARE(a["summary"]["forecast_finish"].toString(),"2026-12-07T12:00");
        QCOMPARE(a["tasks"].toArray().size(),3);
        for(const QJsonValue t:a["tasks"].toArray())QCOMPARE(t["forecast"]["start"].toString(),"2026-12-07T08:00");
        const auto b=call({"solve",chain});
        QCOMPARE(parse(bytes(chain)).input->model.dependencies.size(),2);
        QCOMPARE(b["tasks"][0]["forecast"]["finish"].toString(),"2026-12-07T12:00");
        QCOMPARE(b["tasks"][1]["forecast"]["finish"].toString(),"2026-12-07T17:00");
        QCOMPARE(b["tasks"][2]["forecast"]["finish"].toString(),"2026-12-08T10:00");
        const auto c=solve(base+"[DEPENDENCIES]\nT1 -> T3\nT2 -> T3\n");
        QCOMPARE(c["tasks"][2]["forecast"]["start"].toString(),"2026-12-07T13:00");
        QCOMPARE(c["tasks"][2]["forecast"]["finish"].toString(),"2026-12-07T15:00");
        ProjectDocument calendar;
        QVERIFY(calendar.open(save(path("calendar.pfl"),bytes(chain))).empty());
        QVERIFY(calendar.replaceText(calendar.revision(),calendar.bytes()+"[CALENDAR_EXCEPTIONS]\n2026-12-08 working=false\n").empty());
        const auto d=solve(calendar.bytes());
        QCOMPARE(d["tasks"][2]["forecast"]["finish"].toString(),"2026-12-09T10:00");
        QVERIFY(calendar.undo());
        QCOMPARE(solve(calendar.bytes()).value("tasks")[2]["forecast"]["finish"].toString(),"2026-12-08T10:00");
        const auto e=solve(QByteArray(base).replace(base.indexOf("false"),5,"true"),10);
        QCOMPARE(e["pending_task_ids"].toArray(),QJsonArray{"T1"});
        QCOMPARE(e["summary"]["scheduled_leaf_count"].toInt(),2);
        QVERIFY(e["summary"]["forecast_finish"].isNull());
        const auto friday=solve("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-11T16:00\n[TASKS]\n"
                          "T1 name=\"施工\" duration=2h crew_required=false\nT2 name=\"养护\" type=wait calendar=elapsed duration=2h\n");
        QCOMPARE(friday["tasks"][0]["forecast"]["finish"].toString(),"2026-12-14T09:00");
        QCOMPARE(friday["tasks"][1]["forecast"]["finish"].toString(),"2026-12-11T18:00");
    }
    void deliveryContract(){
        auto schema=call({"schema"});
        auto deliveries=schema["sections"].toObject().value("DELIVERIES").toObject();
        const auto rules=deliveries["byStatus"].toObject();
        const auto fields=deliveries["fields"].toObject();
        QVERIFY(fields["time"]["requiredWhenActive"].toBool());
        QCOMPARE(fields["source"]["references"].toString(),"EVENTS");
        QCOMPARE(rules["expected"]["exactlyOne"].toArray(),(QJsonArray{"time","source"}));
        QCOMPARE(rules["received"]["required"].toArray(),QJsonArray{"time"});
        QCOMPARE(rules["pending"]["forbidden"].toArray(),QJsonArray{"time"});
        QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-10-01T08:00\n[EVENTS]\nEV1 name=\"e\"\n"
            "[MATERIALS]\nM1 name=\"m\" unit=t opening=1 opening_at=2026-10-01T08:00\n[DELIVERIES]\nM1 unit=t quantity=1 status=";
        for(QByteArray status:{"pending","expected","received"})for(bool time:{false,true})for(bool event:{false,true}){
            bool valid=status=="received"?time:status=="expected"?time!=event:!time;
            auto body=fixture+status+(time?" time=2026-10-01T08:00":"")+(event?" source=EV1":"");
            auto file=save(path("到货 条件.pfl"),body);
            QCOMPARE(call({"validate",file},valid?0:4)["status"].toString(),valid?"valid":"error");
        }
    }
    void collaboration(){
        QCOMPARE(call({"schema"}),languageSchema());
        QCOMPARE(call({"schema"}),languageSchema());
        auto raw=bytes(sample("minimal"));
        auto a=save(path("原 工程.pfl"),raw),b=save(path("新 工程.pfl"),QByteArray(raw).replace("2h","3h"));
        QCOMPARE(call({"compare",a,a})["finish_delta_ms"].toInt(),0);
        QCOMPARE(call({"compare",a,b})["finish_delta_ms"].toInt(),3600000);
        QCOMPARE(bytes(a),raw);QCOMPARE(bytes(b),QByteArray(raw).replace("2h","3h"));
    }
    void densePresentation(){
        for(int n:{200,1000}){
            QProcess fixture;
            fixture.start(BENCH_PATH,{"--scenario","dense_equipment","--size",QString::number(n),"--dump-input"});
            QVERIFY(fixture.waitForFinished());
            QCOMPARE(fixture.exitCode(),0);
            auto raw=fixture.readAllStandardOutput();
            auto file=save(path(QString("dense%1.pfl").arg(n)),raw);
            auto parsed=parse(raw);
            QVERIFY2(parsed.input,qPrintable(parsed.diagnostics.value(0).message));
            const auto &input=*parsed.input;
            auto archive=file+".json";
            QByteArray first;
            for(QString command:{"solve","present"}){
                QProcess child;
                auto view=file+"."+command;
                child.start(CLI_PATH,{command,file,"--json","--result",archive,"--view",view,"--view-refs"});
                QVERIFY(child.waitForFinished(120000));
                QCOMPARE(child.exitCode(),0);
                auto output=child.readAllStandardOutput();
                QVERIFY(output.size()<reportLimit);
                if(first.isEmpty())first=output;
                else QCOMPARE(output,first);
                auto data=bytes(archive);
                auto result=readResult(data,input,QFileInfo(file).canonicalFilePath());
                QVERIFY(result.isComplete());
                QCOMPARE(result.dates.size(),n);
                QCOMPARE(result.occupancy.size(),n);
                QVERIFY(result.pendingTaskIds.empty() && result.impossible.empty());
                QVERIFY(result.causes.value(n).size()>=n-1);
                QVERIFY(encodeSchedule(result).size()<=maxScheduleBytes);
                if(command=="present"){
                    auto restored=verifyPresentation(input,result,sha256(raw),data,output,bytes(view));
                    if(n==200)QCOMPARE(restored.report,report(input,result));
                    auto last=restored.report.value("tasks").toArray().last().toObject();
                    QCOMPARE(last["constraints"].toArray().size(),result.causes.value(n).size());
                }
            }
        }
    }
    void elapsedEvent(){
        const auto file=save(path("elapsed.pfl"),R"([FORMAT]
version=1
[PROJECT]
start=2026-11-02T08:00
objective=earliest
[EVENTS]
EV42 name="gate" status=derived calendar=elapsed
)");
        const auto result=file+".json";
        auto doc=call({"solve",file,"--result",result,"--view",file+".view"});
        QCOMPARE(call({"present",file,"--result",result,"--view",file+".second"}),doc);
        auto input=parse(bytes(file));
        QVERIFY(input.input);
        const auto r=readResult(bytes(result),*input.input,QFileInfo(file).canonicalFilePath());
        QVERIFY(r.isComplete());
        QCOMPARE(r.dates.value(42).start,input.input->model.projectStart);
        QCOMPARE(r.dates.value(42).finish,input.input->model.projectStart);
        QVERIFY(r.productiveIntervals.value(42).isEmpty());
    }
    void presentation(){
        QVERIFY(call({"--capabilities"})["engine_build"].toString().size()==64);
        for(auto name:{"minimal","coverage","blocked"}){
            int code=QString(name)=="minimal"?0:10;
            auto src=save(path(QString(name)+" 测试.pfl"),bytes(sample(name)));
            auto result=src+".json";
            QStringList args{src,"--result",result,"--view"};
            auto doc=call(QStringList{"solve"}+args+QStringList{src+".view"},code);
            QCOMPARE(call(QStringList{"present"}+args+QStringList{src+".second"},code),doc);
            QCOMPARE(bytes(src+".view"),bytes(src+".second"));
            for(QString command:{"solve","present"}){
                QProcess child;
                QStringList arguments{command,src,"--progress","--json","--output",src+command+".report"};
                if(command=="present")arguments<< "--result"<<result<<"--view"<<src+".third";
                child.start(CLI_PATH,arguments);
                QVERIFY(child.waitForFinished());
                QCOMPARE(child.exitCode(),code);
                auto out=child.readAllStandardOutput();
                QCOMPARE(out,bytes(src+command+".report"));
                QCOMPARE(businessResult(QJsonDocument::fromJson(out).object()),doc);
                auto log=child.readAllStandardError();
                QVERIFY(log.contains("PF_PROGRESS ") && log.contains("parse") && log.contains("output"));
                QCOMPARE(log.contains("candidate"),command=="solve");
            }
            call({"solve",src,"--result",src},3);
            call({"solve",src,"--result",result},3);
        }
    }
    void engineRegressions(){
        auto engine=[](QString name){return QString(EXAMPLES_DIR)+"../tests/fixtures/engine/"+name+".pfl";};
        const QMap<QString,QPair<QString,QString>> starts{
            {"phase",{"T2","2026-11-02T09:00"}},{"release",{"T4","2026-11-02T10:00"}},{"window",{"T2","2026-11-02T08:00"}}};
        for(auto [fixture,expected]:starts.asKeyValueRange()){
            auto path=engine(fixture);
            auto doc=call({"explain",path,"--task",expected.first});
            QCOMPARE(doc["termination_reason"].toString(),"completed");
            auto item=doc["tasks"].toArray().first().toObject();
            if(fixture=="window"){
                QVERIFY(item["conflicts"].toArray().isEmpty());
                QVERIFY(!doc["search"].toObject()["attempt_conflicts"].toArray().isEmpty());
            }else{
                auto driver=item["driving_constraints"].toArray().first().toObject();
                QCOMPARE(driver["code"].toString(),"CAPACITY");
                QCOMPARE(driver["resource_id"].toString(),"E1");
                QCOMPARE(driver["blocking_tasks"].toArray().first().toString(),"T1");
                if(fixture=="release")QCOMPARE(driver["event_id"].toString(),"EV3");
                else QCOMPARE(driver["release_at"].toString(),"2026-11-02T12:00");
            }
            QCOMPARE(doc["tasks"].toArray().first().toObject()["forecast"].toObject()["start"].toString(),expected.second);
            auto parsed=parse(bytes(path));QVERIFY(parsed.input);
            auto &i=*parsed.input;
            auto snapshot=encode(i);
            QCOMPARE(call({"solve",path}),businessResult(report(i,SchedulingEngine::calculate(i.model,i.options))));
            QCOMPARE(encode(i),snapshot);
        }
        auto pending=call({"solve",sample("blocked")},10);
        QCOMPARE(pending["tasks"].toArray().first().toObject()["pending_roots"].toArray(),QJsonArray{"EV2"});
        QCOMPARE(pending["termination_reason"].toString(),"unresolved");
        QCOMPARE(pending["tasks"].toArray().last().toObject()["conflicts"].toArray().first().toObject()["code"].toString(),"EVENT_PENDING");
    }
    void commands(){
        auto src=sample("construction");auto original=bytes(src);
        auto parsed=parse(original);QVERIFY(parsed.input);
        auto &input=*parsed.input;
        auto result=call({"solve",src});
        QCOMPARE(result,businessResult(report(input,SchedulingEngine::calculate(input.model,input.options))));
        QCOMPARE(call({"solve",src}),result);
        QCOMPARE(call({"validate",src})["status"].toString(),"valid");
        auto one=call({"explain",src,"--task","T103"})["tasks"].toArray();
        QCOMPARE(one.size(),1);QCOMPARE(one.first().toObject()["id"].toString(),"T103");
        auto output=path("normal.pfl");
        call({"format",src,"--output",output});
        QCOMPARE(bytes(output),encode(input));QCOMPARE(call({"solve",output}),result);
        call({"solve",src,"--output",path("result.json")});
        QCOMPARE(businessResult(QJsonDocument::fromJson(bytes(path("result.json"))).object()),result);
        call({"solve",src,"--output",path("missing/output")},3);
        call({"format",src,"--output",src},3);
        call({"explain",src,"--task","EV101"},4);
        call({"validate",sample("invalid")},4);
        call({"validate",save(path("bad"),QByteArray(1,'\xff'))},3);
        call({"solve",path("missing")},3);
        call({"solve",src,"--other"},2);
        call({"solve",src,"--output"},2);
        call({"--version"});call({"--help"});
        QVERIFY(!QFileInfo::exists(path("data/schedule.db")));
        QCOMPARE(bytes(src),original);
    }
    void statuses(){
        QByteArray header="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-01T08:00\n";
        auto warning=call({"validate",sample("blocked")})["diagnostics"].toArray();
        QVERIFY(!warning.isEmpty());QCOMPARE(warning.first().toObject()["severity"].toString(),"warning");
        auto partial=call({"solve",sample("blocked")},10);
        QCOMPARE(partial["status"].toString(),"partial");
        QVERIFY(partial["summary"].toObject()["forecast_finish"].isNull());
        auto diagnostic=save(path("diagnostic"),header+"resource_leveling=allow_overload\n[TASKS]\nT1 name=\"x\" type=wait");
        call({"solve",diagnostic},13);
        auto impossible=save(path("over"),header+"[TASKS]\nT1 name=\"x\" type=wait\n[RESOURCES]\nE1 type=equipment name=\"e\"\n[REQUIREMENTS]\nT1 E1 demand=2");
        call({"solve",impossible},11);
        auto invalid=save(path("invalid"),header+"[EVENTS]\nEV1 name=\"a\" status=planned time=2026-12-02T08:00 earliest=2026-12-03T08:00");
        auto rejected=call({"solve",invalid},10);
        QCOMPARE(rejected["status"].toString(),"partial");
        QCOMPARE(rejected["tasks"][0]["conflicts"][0]["code"].toString(),"PLANNED_BEFORE_BOUND");
        QVERIFY(call({"compare",sample("minimal"),invalid})["finish_delta_ms"].isNull());
    }
    void deadlineAndIncomparableMetrics(){
        auto bytes1=bytes(sample("minimal"));
        bytes1.replace("[PROJECT]","[PROJECT]\nrequired_finish=2026-11-29");
        auto src=save(path("deadline.pfl"),bytes1);
        auto other=save(path("later.pfl"),bytes1.replace("2026-11-29","2026-12-01"));
        auto comparison=call({"compare",src,other});
        QCOMPARE(comparison["baseline"].toObject()["objectives"].toObject()["late_days"].toInt(),2);
        QVERIFY(comparison["objective_deltas"].toObject()["late_days"].isNull());
        QCOMPARE(comparison["objective_limits"].toObject()["late_days"].toString(),"deadline_changed");
        QVERIFY(call({"format",src})["pfl"].toString().contains("required_finish=2026-11-29"));
    }
    void scenarios(){
        auto src=sample("construction");auto original=bytes(src);
        auto equal=call({"compare",src,src});
        for(auto key:{"fact_changes","assumption_changes","task_changes","comparison_limits"})
            QVERIFY(equal[key].toArray().isEmpty());
        QCOMPARE(equal["objective_deltas"].toObject()["crew_idle_ms"].toInteger(-1),0);
        QCOMPARE(equal["finish_delta_ms"].toInteger(),0);
        auto alt=save(path("alt.pfl"),QByteArray(original).replace("2026-12-16T08:00","2026-12-23T08:00"));
        auto diff=call({"compare",src,alt});
        QVERIFY(diff["fact_changes"].toArray().isEmpty());
        QVERIFY(!diff["assumption_changes"].toArray().isEmpty());
        QVERIFY(!diff["task_changes"].toArray().isEmpty());
        auto fact=save(path("facts.pfl"),QByteArray(original).replace("opening=80","opening=81").replace("completed=30","completed=31"));
        diff=call({"compare",src,fact});
        QCOMPARE(diff["fact_changes"].toArray().size(),2);
        QVERIFY(diff["assumption_changes"].toArray().isEmpty());
        QVERIFY(diff["finish_delta_ms"].isNull());
        QVERIFY(diff["objective_deltas"].toObject()["crew_idle_ms"].isNull());
        QVERIFY(call({"compare",src,sample("blocked")})["finish_delta_ms"].isNull());
        call({"compare",src,alt,"--output",alt},3);
        auto changed=save(path("confirmed.pfl"),QByteArray(original).replace("2026-12-13T17:00","2026-12-13T16:00"));
        auto actual=call({"compare",src,changed})["fact_changes"].toArray();
        QSet<QString> categories;
        for(auto item:actual)categories.insert(item.toObject()["entity"].toString());
        QVERIFY(categories.contains("EVENTS") && categories.contains("SPACE_STATE") && categories.contains("ACTUAL_CONSUMPTION"));
        QCOMPARE(bytes(src),original);
    }
    void rejectRemovedCommands(){
        for(auto verb:{"import-db","export-db","migrate-db"})
            QVERIFY(call({verb,"unknown"},2)["diagnostics"].toArray().first().toObject()["message"].toString().contains("命令或选项不匹配"));
    }

    void presentRevalidatesArchives(){
        const QString inputPath=save(path("check.pfl"),QByteArray("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"甲\" duration=4h crew_required=false\n"));
        const auto source=QFileInfo(inputPath).canonicalFilePath();
        auto parsed=parse(bytes(inputPath));
        QVERIFY(parsed.input);
        auto result=solve(*parsed.input);
        QVERIFY(result.isComplete());
        const auto good=path("good.result.json");
        const auto solved=call({"solve",inputPath,"--result",good});
        const auto presented=call({"present",inputPath,"--result",good,"--view",path("good.view.json")});
        QCOMPARE(presented,solved);
        // A consistent envelope whose payload violates hard constraints must not pass as valid.
        auto bad=result;
        bad.dates[1].finish=bad.dates[1].start.addSecs(3600);
        bad.forecast[1]=bad.dates[1];
        bad.productiveIntervals[1]={bad.dates[1]};
        const auto archive=path("bad.result.json");
        QVERIFY(!save(archive,resultFile(bad,source)).isEmpty());
        const auto original=bytes(archive);
        const auto view=path("bad.view.json");
        const auto rejected=call({"present",inputPath,"--result",archive,"--view",view},12);
        QCOMPARE(rejected["status"].toString(),QString("invalid"));
        QVERIFY(!rejected["violations"].toArray().isEmpty());
        QVERIFY(rejected["diagnostics"].toArray().size()>0);
        QVERIFY(!QFileInfo::exists(view));
        QCOMPARE(bytes(archive),original);
        // Legacy v1 archives without producer metadata still present normally.
        auto legacy=result;
        legacy.producerBuild.clear();
        const auto legacyPath=path("legacy.result.json");
        QVERIFY(!save(legacyPath,resultFile(legacy,source)).isEmpty());
        const auto legacyDoc=call({"present",inputPath,"--result",legacyPath,"--view",path("legacy.view.json")});
        QCOMPARE(legacyDoc["status"].toString(),QString("feasible"));
        QCOMPARE(legacyDoc["tasks"].toArray().first().toObject()["forecast"].toObject()["finish"].toString(),
                 QString("2026-12-07T12:00"));
    }
    void presentRejectsCapacityAfterLargeHistory(){
        const QByteArray base=
            "[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-28T08:00\n"
            "[RESOURCES]\nE1 name=\"设备\" type=equipment capacity=%CAP%\n"
            "[RESOURCE_CAPACITY]\nE1 2026-12-28 capacity=1000000000\n"
            "[TASKS]\nT1 name=\"大占用\" duration=1h crew_required=false\n"
            "T2 name=\"小占用\" duration=1h crew_required=false earliest=2026-12-29T08:00\n"
            "[REQUIREMENTS]\nT1 E1 demand=1000000000\nT2 E1 demand=1\n";
        const QString okPath=save(path("history-ok.pfl"),QByteArray(base).replace("%CAP%",QByteArray("1")));
        const QString badPath=save(path("history-bad.pfl"),QByteArray(base).replace("%CAP%",QByteArray("0")));
        auto okParsed=parse(bytes(okPath),okPath);
        auto badParsed=parse(bytes(badPath),badPath);
        QVERIFY(okParsed.input && badParsed.input);
        auto result=solve(*okParsed.input);
        QVERIFY(result.isComplete());
        const auto source=QFileInfo(badPath).canonicalFilePath();
        result.inputDigest=fingerprint(*badParsed.input);
        const auto archive=path("history-bad.result.json");
        QVERIFY(!save(archive,resultFile(result,source)).isEmpty());
        const auto original=bytes(archive);
        const auto view=path("history-bad.view.json");
        const auto rejected=call({"present",badPath,"--result",archive,"--view",view},12);
        QCOMPARE(rejected["status"].toString(),QString("invalid"));
        QVERIFY(!rejected["violations"].toArray().isEmpty());
        QVERIFY(rejected["diagnostics"].toArray().size()>0);
        QVERIFY(!QFileInfo::exists(view));
        QCOMPARE(bytes(archive),original);
    }
    void decimalDurationAndCrewLimitCli(){
        const QString file=save(path("decimal.pfl"),QByteArray("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n"
            "[TASKS]\nT1 name=\"甲\" duration=2.05h crew_required=false\n"));
        const auto doc=call({"solve",file});
        QCOMPARE(doc["tasks"].toArray().first().toObject()["forecast"].toObject()["finish"].toString(),
                 QString("2026-12-07T10:03"));
        const QString tiny=save(path("tiny.pfl"),QByteArray("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n"
            "crew_max_daily_hours=0.0001\n[TASKS]\nT1 name=\"甲\" duration=1min crew_required=true\n"));
        const auto error=call({"validate",tiny},4);
        QVERIFY(error["diagnostics"].toArray().first().toObject()["message"].toString().contains("可表示精度"));
    }
    void zeroQuantityAndLagCli(){
        const QString demand=save(path("tiny-stock.pfl"),QByteArray(
            "[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-28T08:00\n[TASKS]\n"
            "T1 name=\"需求\" duration=1h crew_required=false\n[MATERIALS]\n"
            "M1 name=\"砂\" unit=t opening=0 opening_at=2026-12-28T08:00\n"
            "[MATERIAL_DEMANDS]\nT1 M1 quantity=1e-10 unit=t\n"));
        const auto partial=call({"solve",demand},10);
        QCOMPARE(partial["status"].toString(),QString("partial"));
        QCOMPARE(partial["pending_task_ids"].toArray(),QJsonArray{"T1"});
        QVERIFY(partial["tasks"].toArray().first().toObject()["forecast"].isNull());
        const QString zeroCapacity=save(path("tiny-capacity.pfl"),QByteArray(
            "[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-29T08:00\n"
            "[RESOURCES]\nE1 name=\"设备\" type=equipment capacity=0\n[TASKS]\n"
            "T1 name=\"任务\" duration=1h crew_required=false\n[REQUIREMENTS]\nT1 E1 demand=1e-10\n"));
        const auto impossible=call({"solve",zeroCapacity},11);
        QCOMPARE(impossible["status"].toString(),QString("infeasible"));
        QVERIFY(!impossible["publishable"].toBool());
        QCOMPARE(impossible["pending_task_ids"].toArray(),QJsonArray{"T1"});
        const QString daily=save(path("daily-capacity.pfl"),QByteArray(
            "[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-28T08:00\n"
            "[RESOURCES]\nE1 name=\"设备\" type=equipment capacity=0\n"
            "[RESOURCE_CAPACITY]\nE1 2026-12-29 capacity=1\n[TASKS]\n"
            "T1 name=\"任务\" duration=1h crew_required=false\n[REQUIREMENTS]\nT1 E1 demand=1e-10\n"));
        const auto opened=call({"solve",daily});
        QCOMPARE(opened["tasks"].toArray().first().toObject()["forecast"].toObject()["start"].toString(),
                 QString("2026-12-29T08:00"));
        const QString lag=save(path("zero-lag.pfl"),QByteArray(
            "[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-28T08:00\n[TASKS]\n"
            "T1 name=\"前置\" duration=4h crew_required=false\n"
            "T2 name=\"自然等待\" type=wait duration=2h calendar=elapsed crew_required=false\n"
            "T4 name=\"工作日任务\" duration=1h crew_required=false\n[EVENTS]\n"
            "EV3 name=\"派生自然\" status=derived calendar=elapsed\n[DEPENDENCIES]\n"
            "T1 -> EV3 lag_days=0 calendar=workday\nT1 -> T2 lag_days=0 calendar=workday\n"
            "T1 -> T4 lag_days=0 calendar=workday\n"));
        const auto solved=call({"solve",lag});
        const auto task=[&](QString id){
            for(const auto &entry:solved["tasks"].toArray())
                if(entry.toObject()["id"].toString()==id)return entry.toObject();
            return QJsonObject{};
        };
        QCOMPARE(task("T1")["forecast"].toObject()["finish"].toString(),QString("2026-12-28T12:00"));
        QCOMPARE(task("T2")["forecast"].toObject()["start"].toString(),QString("2026-12-28T12:00"));
        QCOMPARE(task("T2")["forecast"].toObject()["finish"].toString(),QString("2026-12-28T14:00"));
        QCOMPARE(task("EV3")["forecast"].toObject()["start"].toString(),QString("2026-12-28T12:00"));
        QCOMPARE(task("T4")["forecast"].toObject()["start"].toString(),QString("2026-12-28T13:00"));
        QVERIFY(solved["violations"].toArray().isEmpty());
    }
};

QTEST_GUILESS_MAIN(CliTests)
#include "cli_tests.moc"
