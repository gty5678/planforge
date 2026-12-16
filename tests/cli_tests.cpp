#include "report_test.h"
#ifdef PLANFORGE_HAS_STORAGE
#include "planforge/application.h"
#include <QSqlError>
#endif
#include "planforge/text/pfl.h"
#include <QtTest>
#include <QProcess>
using namespace pf;
using namespace pf::text;

namespace {
QString sample(QString name){return QString(EXAMPLES_DIR)+name+".pf";}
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
#ifdef PLANFORGE_HAS_STORAGE
    void migrateProject(){
        const auto source=path("旧工程.db");
        Database db(source);
        auto process=db.addProcessTemplate({0,"准备"});
        WorkTemplateStep step;
        step.templateId=process;
        step.name="开工";
        step.type=ActivityType::Inspection;
        auto first=db.addWorkTemplateStep(step);
        step.name="检查";
        auto second=db.addWorkTemplateStep(step);
        db.addWorkTemplateStepDependency(process,{first,second});
        db.createWorkTemplateInstance(process,"现场");
        PathSegment edge;
        edge.name="通道";
        edge.fromNodeId=db.addPathNode({0,"入口"});
        edge.toNodeId=db.addPathNode({0,"出口"});
        auto segment=db.addPathSegment(edge);
        auto route=db.addRouteTemplate({0,"运输"});
        db.addRouteTemplateStep({0,route,segment,10});
        SchedulingService(db).recalculate();
        auto original=bytes(source);
        auto target=path("迁移");
        QStringList args{"migrate-db",source,"--output",target};
        QCOMPARE(call(args+QStringList{"--dry-run"})["status"].toString(),"dry_run");
        QVERIFY(!QFileInfo::exists(target));
        QVERIFY(call(args)["schedule_equal"].toBool());
        QCOMPARE(bytes(source),original);
        auto parsed=parse(bytes(target+"/project.pfl"));
        QVERIFY(parsed.input);
        QCOMPARE(parsed.input->catalog.segments.size(),1);
        QCOMPARE(parsed.input->model.dependencies.first().sourceType,"work_template");
        QVERIFY(!QJsonDocument::fromJson(bytes(target+"/legacy.json")).object()["schedule_runs"].toArray().isEmpty());
        call(args,5);
    }
#endif
    void engineRegressions(){
        auto engine=[](QString name){return QString(EXAMPLES_DIR)+"../tests/fixtures/engine/"+name+".pf";};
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
#ifdef PLANFORGE_HAS_STORAGE
        auto source=engine("quantity"),db=path("demand.db"),back=path("recovered.pf");
        call({"import-db",source,"--output",db});call({"export-db",db,"--output",back});
        QCOMPARE(call({"solve",source}),call({"solve",back}));
        QCOMPARE(Database(db).tasks().first().execution.actualDemand.value(1),1.5);
#endif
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
        auto output=path("normal.pf");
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
        auto rejected=call({"solve",invalid},12);
        QVERIFY(!rejected["violations"].toArray().isEmpty());
        QVERIFY(call({"compare",sample("minimal"),invalid})["finish_delta_ms"].isNull());
    }
    void deadlineAndIncomparableMetrics(){
        auto bytes1=bytes(sample("minimal"));
        bytes1.replace("[PROJECT]","[PROJECT]\nrequired_finish=2026-11-29");
        auto src=save(path("deadline.pf"),bytes1);
        auto other=save(path("later.pf"),bytes1.replace("2026-11-29","2026-12-01"));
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
        auto alt=save(path("alt.pf"),QByteArray(original).replace("2026-12-16T08:00","2026-12-23T08:00"));
        auto diff=call({"compare",src,alt});
        QVERIFY(diff["fact_changes"].toArray().isEmpty());
        QVERIFY(!diff["assumption_changes"].toArray().isEmpty());
        QVERIFY(!diff["task_changes"].toArray().isEmpty());
        auto fact=save(path("facts.pf"),QByteArray(original).replace("opening=80","opening=81").replace("completed=30","completed=31"));
        diff=call({"compare",src,fact});
        QCOMPARE(diff["fact_changes"].toArray().size(),2);
        QVERIFY(diff["assumption_changes"].toArray().isEmpty());
        QVERIFY(diff["finish_delta_ms"].isNull());
        QVERIFY(diff["objective_deltas"].toObject()["crew_idle_ms"].isNull());
        QVERIFY(call({"compare",src,sample("blocked")})["finish_delta_ms"].isNull());
        call({"compare",src,alt,"--output",alt},3);
        auto changed=save(path("confirmed.pf"),QByteArray(original).replace("2026-12-13T17:00","2026-12-13T16:00"));
        auto actual=call({"compare",src,changed})["fact_changes"].toArray();
        QSet<QString> categories;
        for(auto item:actual)categories.insert(item.toObject()["entity"].toString());
        QVERIFY(categories.contains("EVENTS") && categories.contains("SPACE_STATE") && categories.contains("ACTUAL_CONSUMPTION"));
        QCOMPARE(bytes(src),original);
    }
#ifdef PLANFORGE_HAS_STORAGE
    void database(){
        auto src=sample("construction"),dbpath=path("new.planforge"),out=path("back.pf");
        call({"import-db",src,"--output",dbpath,"--dry-run"});
        QVERIFY(!QFileInfo::exists(dbpath));
        call({"import-db",src,"--output",dbpath});
        auto original=bytes(dbpath);
        call({"export-db",dbpath,"--output",dbpath+"-wal"},3);
        call({"import-db",src,"--output",dbpath},5);
        call({"export-db",dbpath,"--output",out});
        QCOMPARE(bytes(dbpath),original);QCOMPARE(call({"solve",src}),call({"solve",out}));
        Database db(dbpath);QVERIFY(!db.currentScheduleRunId());
        auto saved=SchedulingService(db).recalculate();
        auto parsed=parse(bytes(src));QVERIFY(parsed.input);
        auto cli=call({"solve",src});
        QCOMPARE(businessResult(report(*parsed.input,saved.result)),cli);
        const auto loaded=Database(dbpath).loadSchedule();
        QVERIFY(!loaded.stale && !loaded.legacy);
        QCOMPARE(businessResult(report(*parsed.input,loaded)),cli);
        QCOMPARE(loaded.search.elapsedMs,saved.result.search.elapsedMs);
        original=bytes(dbpath);
        call({"export-db",dbpath,"--output",out});
        QCOMPARE(bytes(dbpath),original);
        auto history=parse(bytes(out));QVERIFY(history.input);
        QCOMPARE(history.input->sourceRun,saved.runId);
        QVERIFY(history.input->model.tasks.first().previousDates.has_value());
        auto rejected=path("rejected.db");
        call({"import-db",out,"--output",rejected},5);
        auto duplicate=save(path("dup.pf"),bytes(src).replace("砌筑二班","砌筑一班"));
        call({"import-db",duplicate,"--output",rejected},5);
        call({"import-db",sample("invalid"),"--output",rejected},4);
        QVERIFY(!QFileInfo::exists(rejected));
    }
    void migrationAndTemplates(){
        auto file=path("old.db"),out=path("expanded.pf");
        Database db(file);
        int a=db.addProcessTemplate({0,"甲"}),b=db.addProcessTemplate({0,"乙"});
        db.addProcessTemplateDependency({a,b,0.5,LagCalendar::Workday,"handover"});
        Activity parent;parent.name="分区";
        Activity child;child.parentId=db.addTask(parent);
        child.name="甲";child.processTemplateId=a;
        int id=db.addTask(child);
        child.name="乙";child.processTemplateId=b;
        db.addTask(child);
        db.session([&](DatabaseSession &s){
            s.execute("DELETE FROM dependencies");
            s.execute("ALTER TABLE tasks ADD COLUMN calculated_start TEXT");
            s.execute("ALTER TABLE tasks ADD COLUMN calculated_finish TEXT");
            s.execute("UPDATE tasks SET calculated_start='2026-09-07T08:00',calculated_finish='2026-09-07T17:00' WHERE id=?",{id});
        });
        auto original=bytes(file);
        call({"export-db",file,"--output",out});
        QCOMPARE(bytes(file),original);
        QVERIFY(db.dependencies().isEmpty());
        call({"migrate-db",file,"--output",path("process-native")});
        auto project=parse(bytes(path("process-native/project.pfl")));
        QVERIFY(project.input);
        QCOMPARE(project.input->model.dependencies.first().templateRelationId.value(),1);
        QCOMPARE(bytes(file),original);
        auto parsed=parse(bytes(out));QVERIFY(parsed.input);
        const auto &m=parsed.input->model;
        QCOMPARE(m.dependencies.size(),1);
        QCOMPARE(m.dependencies.first().sourceType,"process_template");
        QCOMPARE(m.dependencies.first().lagDays,0.5);
        QVERIFY(m.tasks[1].previousDates);
        QCOMPARE(m.tasks[1].execution.status,ExecutionStatus::Unknown);
    }
    void wal(){
        auto file=path("wal.db"),out=path("wal.pf");
        Database db(file);
        auto connection=QSqlDatabase::addDatabase("QSQLITE","writer");
        connection.setDatabaseName(file);QVERIFY(connection.open());
        {
            QSqlQuery q(connection);
            QVERIFY(q.exec("PRAGMA journal_mode=WAL"));q.finish();
            QVERIFY(q.exec("UPDATE schedule_settings SET plan_name='WAL'"));
            auto original=bytes(file);auto log=bytes(file+"-wal");QVERIFY(!log.isEmpty());
            call({"export-db",file,"--output",out});
            call({"migrate-db",file,"--output",path("wal-native")});
            auto migrated=parse(bytes(path("wal-native/project.pfl")));
            QVERIFY(migrated.input);
            QCOMPARE(migrated.input->name,"WAL");
            QCOMPARE(bytes(file),original);QCOMPARE(bytes(file+"-wal"),log);
            auto input=parse(bytes(out));QVERIFY(input.input);
            QCOMPARE(input.input->name,"WAL");
        }
        connection.close();connection={};QSqlDatabase::removeDatabase("writer");
    }
#else
    void storageDisabled(){
        for(auto verb:{"import-db","export-db"})
            QVERIFY(call({verb,"unknown"},2)["diagnostics"].toArray().first().toObject()["message"].toString().contains("PLANFORGE_BUILD_STORAGE=OFF"));
    }
#endif
};
QTEST_GUILESS_MAIN(CliTests)
#include "cli_tests.moc"
