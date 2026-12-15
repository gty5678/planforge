#include "workface_fixtures.h"
#include <QtTest>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include "planforge/database.h"
#include "planforge/scheduler.h"
using namespace pf;
namespace {
QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("测试样本无法读取");
    return file.readAll();
}
// sqlite dump quoting may include semicolons inside names and notes.
QStringList statements(const QString &script) {
    QStringList result;
    QString current;
    bool quoted = false;
    for (qsizetype i=0;i<script.size();++i) {
        auto ch=script[i]; current+=ch;
        if (ch=='\'') {
            if (quoted && i+1<script.size() && script[i+1]=='\'') current+=script[++i];
            else quoted=!quoted;
        }
        if (ch==';' && !quoted) { result.append(current); current.clear(); }
    }
    if (!current.trimmed().isEmpty()) result.append(current);
    return result;
}
QJsonObject snapshot(const Database &db) {
    QJsonObject result;
    db.session([&](DatabaseSession &s) {
        for (const auto &table:s.rows("SELECT name FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%' ORDER BY name")) {
            auto name=table["name"].toString();
            // These native tables are covered by UI round-trip tests.
            if (name=="view_expansion" || name=="material_deliveries" || name=="activity_execution" || name=="actual_occupancy" || name=="process_productivity" || name=="task_production" || name=="space_rules" || name=="schedule_audit" || name=="schedule_occupancy" || name=="materials" || name=="stock_entries") continue;
            const auto nativeColumns=name=="task_schedule_results"?QStringList{"productive_intervals","execution_status","forecast_minutes"}:
                                     name=="tasks"?QStringList{"manual_order","independent_crew","crew_occupancy"}:
                                     name=="task_resource_demands"?QStringList{"occupancy","phase_minutes","release_event_id"}:
                                     name=="crew_calendar_exceptions"?QStringList{"daily_capacity"}:QStringList{};
            // Names originate from SQLite schema, quote as identifiers.
            auto escaped=name; escaped.replace('"',"\"\""); escaped='"'+escaped+'"';
            QJsonObject columns;
            for (const auto &c:s.rows("PRAGMA table_info("+escaped+")")) {
                // Native extensions have separate round-trip tests.
                if(nativeColumns.contains(c["name"].toString()))continue;
                columns[c["name"].toString()]=QJsonObject{{"type",c["type"].toString()},{"notnull",c["notnull"].toInt()},
                    {"default",c["dflt_value"].isNull()?QJsonValue(QJsonValue::Null):QJsonValue(c["dflt_value"].toString())},{"pk",c["pk"].toInt()}};
            }
            QVector<QJsonObject> rows;
            for (auto row:s.rows("SELECT * FROM "+escaped)) {
                row.remove("created_at"); row.remove("updated_at");
                for (const auto &column:nativeColumns) row.remove(column);
                QJsonObject json;
                for (auto it=row.cbegin();it!=row.cend();++it)
                    json[it.key()]=it.value().isNull()?QJsonValue(QJsonValue::Null):QJsonValue::fromVariant(it.value());
                rows.append(json);
            }
            // Compare row multisets without relying on SQL iteration order.
            std::sort(rows.begin(),rows.end(),[](const auto &a,const auto &b){return QJsonDocument(a).toJson(QJsonDocument::Compact)<QJsonDocument(b).toJson(QJsonDocument::Compact);});
            QJsonArray array;
            for (const auto &row:rows) array.append(row);
            result[name]=QJsonObject{{"columns",columns},{"rows",array}};
        }
    });
    return result;
}
void sortExpectedRows(QJsonObject &object) {
    for (const auto &name:object.keys()) {
        auto table=object[name].toObject(); auto array=table["rows"].toArray();
        QVector<QJsonObject> rows;
        for (const auto &row:array) rows.append(row.toObject());
        std::sort(rows.begin(),rows.end(),[](const auto &a,const auto &b){return QJsonDocument(a).toJson(QJsonDocument::Compact)<QJsonDocument(b).toJson(QJsonDocument::Compact);});
        array={}; for (const auto &row:rows) array.append(row);
        table["rows"]=array; object[name]=table;
    }
}
void expectFinishToStartRelations(QJsonObject &snapshot) {
    // The original MM captures retain their relation types for historical comparison.
    for (const auto *name:{"dependencies", "process_template_dependencies", "work_template_step_dependencies"}) {
        auto table=snapshot[name].toObject();
        QJsonArray rows;
        for (const auto &entry:table["rows"].toArray()) {
            auto row=entry.toObject();
            row["relation_type"]="FS";
            rows.append(row);
        }
        table["rows"]=rows;
        snapshot[name]=table;
    }
}
}
class DatabaseTests: public QObject {
    Q_OBJECT
private slots:
    void templateRateCanBeCopiedAndOverridden(){
        QTemporaryDir dir;Database db(dir.filePath("production.db"));int process=db.addProcessTemplate({0,"砌筑"});
        Activity task;task.name="砌筑";task.processTemplateId=process;int first=db.addTask(task);
        db.saveProduction(first,{DurationMode::QuantityDriven,10,"m²",2,1},true);
        auto copy=db.copyProcessTemplateFrom(db,process);auto standard=db.productionStandard(copy).value();standard.quantity=16;
        task.processTemplateId=copy;int next=db.addTask(task);db.saveProduction(next,standard);QCOMPARE(forecastMinutes(db.task(next).value()).value(),480);
        standard.unitsPerCrewHour=4;db.saveProduction(next,standard);QCOMPARE(forecastMinutes(db.task(next).value()).value(),240);
        QCOMPARE(db.productionStandard(copy)->unitsPerCrewHour,2.0);
    }
    void productionAndOccupancyRoundTrip(){
        QTemporaryDir dir;auto path=dir.filePath("prod.db");Database db(path);Resource machine;machine.type=ResourceType::Equipment;machine.name="泵";
        int pump=db.addResource(machine);Activity task;task.name="泵送";int id=db.addTask(task,{pump});
        machine.id=pump;machine.occupancy=OccupancyMode::ProductiveTime;db.saveOccupancy(id,OccupancyMode::FullActivitySpan,{machine});
        db.saveProduction(id,{DurationMode::QuantityDriven,60,"m³",2.0,1.0});auto reopened=Database(path).task(id).value();
        QCOMPARE(reopened.crewOccupancy,OccupancyMode::FullActivitySpan);QCOMPARE(reopened.resources.first().occupancy,OccupancyMode::ProductiveTime);
        QCOMPARE(forecastMinutes(reopened).value(),1800);
        Activity gate;gate.type=ActivityType::Milestone;gate.durationMinutes=0;gate.name="释放";
        machine.occupancy=OccupancyMode::UntilReleaseEvent;machine.releaseEventId=db.addTask(gate);
        db.saveOccupancy(id,OccupancyMode::ProductiveTime,{machine});
        QCOMPARE(Database(path).task(id)->resources.first().releaseEventId,machine.releaseEventId);
    }
    void executionRoundTrip() {
        QTemporaryDir dir;auto path=dir.filePath("site.planforge");Database db(path);
        Activity task;task.name="实绩";int id=db.addTask(task);
        QCOMPARE(db.task(id)->execution.status,ExecutionStatus::Unknown);
        ActivityExecution facts;facts.status=ExecutionStatus::Completed;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,db.saveExecution(id,facts));
        facts.actualStart=civil(QDate(2026,11,2),QTime(7,15));facts.actualFinish=facts.actualStart.addSecs(600);
        facts.actualWorkIntervals={{facts.actualStart,facts.actualFinish}};db.saveExecution(id,facts);
        facts.actualWorkIntervals.first().finish=facts.actualFinish.addSecs(1);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,db.saveExecution(id,facts));
        auto saved=Database(path).task(id)->execution;
        QCOMPARE(saved.status,ExecutionStatus::Completed);QCOMPARE(saved.actualWorkIntervals.first().finish,facts.actualFinish);
        QVERIFY(!saved.actualCrewId);
    }
    void sharedTemplateCopyIsIndependent() {
        QTemporaryDir dir;
        Database shared(dir.filePath("public.db")),project(dir.filePath("project.db")),other(dir.filePath("other.db"));
        int source=shared.addProcessTemplate({0,"砌筑","瓦工","公共工艺"});
        WorkTemplateStep step;step.templateId=source;step.name="施工";step.durationMinutes=125;step.noisy=true;
        int a=shared.addWorkTemplateStep(step);step.name="养护";step.type=ActivityType::Waiting;step.calendar=CalendarType::Elapsed;int b=shared.addWorkTemplateStep(step);
        shared.addWorkTemplateStepDependency(source,{a,b,1,LagCalendar::Workday,"process"});
        int copy=project.copyProcessTemplateFrom(shared,source);
        auto steps=project.workTemplateSteps(copy);QCOMPARE(steps.size(),2);QCOMPARE(steps[0].durationMinutes,125);QVERIFY(steps[0].noisy);QCOMPARE(steps[1].calendar,CalendarType::Elapsed);
        auto rules=project.workTemplateStepDependencies(copy);QCOMPARE(rules.size(),1);QCOMPARE(rules[0].predecessor,steps[0].id);QCOMPARE(rules[0].successor,steps[1].id);QCOMPARE(rules[0].calendar,LagCalendar::Workday);
        project.updateProcessTemplate(copy,{copy,"项目砌筑","瓦工","定制"});
        QCOMPARE(shared.processTemplates().first().name,QStringLiteral("砌筑"));
        other.copyProcessTemplateFrom(shared,source);QCOMPARE(other.processTemplates().size(),1);
        project.copyProcessTemplateFrom(shared,source);project.copyProcessTemplateFrom(shared,source);QCOMPARE(project.processTemplates().size(),3);
        shared.deleteProcessTemplate(source);QCOMPARE(project.workTemplateSteps(copy).size(),2);
        QCOMPARE(project.tasks().size(),0);
        QVERIFY_EXCEPTION_THROWN(project.copyProcessTemplateFrom(shared,source),std::invalid_argument);
        QCOMPARE(project.processTemplates().size(),3);
    }

    void editingOneSegmentUpdatesDisplayedSummaryTotal() {
        QTemporaryDir dir;Database db(dir.filePath("schedule.db"));Activity summary;summary.name="卫生间反梁";summary.durationMinutes=960;int parent=db.addTask(summary);auto segments=db.splitTaskByWorkfaces(parent,workfaceSplits(db,4,240));auto first=*db.task(segments.first());first.durationMinutes=120;db.updateTask(first.id,first);QCOMPARE(db.task(parent)->durationMinutes,840);QCOMPARE(db.tasks().first().durationMinutes,840);
        auto renamed=*db.task(parent);renamed.name="反梁（改名）";db.updateTask(parent,renamed);auto children=db.directChildren(parent);QCOMPARE(children.size(),4);QCOMPARE(children[0].durationMinutes,120);for(int i=1;i<4;++i)QCOMPARE(children[i].durationMinutes,240);
    }
    void crewCalendarBatchRollsBackIfAnyDateIsInvalid() {
        QTemporaryDir dir;Database db(dir.filePath("schedule.db"));Resource crew;crew.name="批量日历事务";crew.type=ResourceType::Crew;int id=db.addResource(crew);db.saveCrewCalendarExceptions(id,{QDate(2026,11,2),QDate(2026,11,3)},false,"原说明");
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.saveCrewCalendarExceptions(id,{QDate(2026,11,2),QDate(2026,11,4),QDate()},true,"不应部分保存",2));auto rows=db.crewCalendarExceptions(id);QCOMPARE(rows.size(),2);for(const auto &entry:rows){QVERIFY(!entry.working);QVERIFY(!entry.capacity);QCOMPARE(entry.name,QStringLiteral("原说明"));}
        db.deleteCrewCalendarExceptions(id,{QDate(2026,11,2),QDate(2026,11,3)});QVERIFY(db.crewCalendarExceptions(id).isEmpty());
    }
    void referenceParity_data() {
        QTest::addColumn<QString>("fixture");
        for (const auto *name:{"current","legacy","empty_legacy"}) QTest::newRow(name)<<QString::fromLatin1(name);
    }
    void referenceParity() {
      try {
        QFETCH(QString,fixture);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto path=dir.filePath("schedule.db");
        {
            DatabaseSession s(path);
            s.execute("PRAGMA defer_foreign_keys = ON");
            const auto script=statements(QString::fromUtf8(read(QStringLiteral(FIXTURE_DIR)+"/"+fixture+".sql")));
            for (const auto &sql:script) if (sql.trimmed().startsWith("CREATE TABLE")) s.execute(sql);
            for (const auto &sql:script) if (!sql.trimmed().startsWith("CREATE TABLE")) s.execute(sql);
            s.commit();
        }
        Database db(path);
        auto expected=QJsonDocument::fromJson(read(QStringLiteral(FIXTURE_DIR)+"/"+fixture+".json")).object();
        expectFinishToStartRelations(expected);
        if (fixture!="empty_legacy") {
            auto table=expected["schedule_runs"].toObject();
            auto runs=table["rows"].toArray();
            auto archived=runs[0].toObject();
            archived["is_current"]=0;
            runs[0]=archived;
            table["rows"]=runs;
            expected["schedule_runs"]=table;
            QVERIFY_THROWS_EXCEPTION(std::runtime_error, db.session([](DatabaseSession &s) {
                s.execute("UPDATE dependencies SET relation_type='SS' WHERE id=1");
            }));
        }
        sortExpectedRows(expected);
        auto actual=snapshot(db);
        for (const auto &name:expected.keys()) QCOMPARE(actual[name],expected[name]);
        QCOMPARE(actual.keys(),expected.keys());
        Database reopened(path);
        QCOMPARE(snapshot(reopened),actual);
        if(reopened.currentScheduleRunId()){
            auto prior=reopened.loadSchedule();
            QVERIFY(prior.legacy);
            QVERIFY(!prior.publishable());
            QVERIFY(prior.actuals.isEmpty());
        }
        for(const auto &activity:reopened.tasks()){
            QCOMPARE(activity.execution.status,ExecutionStatus::Unknown);QVERIFY(!activity.execution.actualCrewId);
            QCOMPARE(activity.production.mode,DurationMode::Fixed);
        }
        QVERIFY(reopened.siteConditions().materials.isEmpty());
    } catch (const std::exception &error) {
        QFAIL(error.what());
      }
    }
    void transactionsAndVersionHistory() {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        Database db(dir.filePath("数据库.db"));
        db.session([](DatabaseSession &s){s.execute("INSERT INTO tasks(name) VALUES(?)",{QStringLiteral("施工'; DROP TABLE tasks; --")});});
        StoredScheduleResult scheduled;
        scheduled.dates=Span{civil(QDate(2026,11,2),QTime(8,0)),civil(QDate(2026,11,2),QTime(17,0))};
        scheduled.totalFloat=0; scheduled.freeFloat=0;
        const auto first=db.saveSchedule({{1,scheduled}},"第一次");
        StoredScheduleResult waiting; waiting.reason="等待班组";
        const auto second=db.saveSchedule({{1,waiting}},"第二次");
        QCOMPARE(db.currentScheduleRunId().value(),second);
        QCOMPARE(db.scheduleRuns().size(),2);
        db.setCurrentScheduleRun(first);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.setCurrentScheduleRun(999));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, db.saveSchedule({{999,scheduled}},"非法任务"));
        QCOMPARE(db.currentScheduleRunId().value(),first);
        QCOMPARE(db.scheduleRuns().size(),2);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, db.session([](DatabaseSession &s){s.execute("INSERT INTO tasks(name) VALUES('回滚')");throw std::runtime_error("模拟失败");}));
        db.session([&](DatabaseSession &s){
            QCOMPARE(s.rows("SELECT * FROM tasks").size(),1);
            QCOMPARE(s.rows("PRAGMA foreign_keys").first()["foreign_keys"].toInt(),1);
            QCOMPARE(s.rows("SELECT start FROM task_schedule_results WHERE run_id=?",{first}).first()["start"].toString(),QStringLiteral("2026-11-02T08:00"));
            QVERIFY(s.rows("SELECT start FROM task_schedule_results WHERE run_id=?",{second}).first()["start"].isNull());
            s.execute("DELETE FROM tasks WHERE id=1");
            QVERIFY(s.rows("SELECT * FROM task_schedule_results").isEmpty());
            QCOMPARE(s.rows("SELECT * FROM schedule_runs").size(),2);
        });
    }
    void taskLifecycleAndInheritance() {
        QTemporaryDir dir; QVERIFY(dir.isValid()); Database db(dir.filePath("schedule.db"));
        Activity parent; parent.name="汇总工序"; parent.durationMinutes=960;
        parent.earliestStart=civil(QDate(2026,11,3),QTime(8,0));
        int parentId=db.addTask(parent);
        Activity child; child.name="第一段"; child.parentId=parentId;
        int childId=db.addTask(child); child.name="第二段"; int secondId=db.addTask(child);
        auto tasks=db.tasks();
        QCOMPARE(tasks.size(),3); QCOMPARE(tasks[1].earliestStart,parent.earliestStart);
        QCOMPARE(db.descendantIds(parentId).size(),2);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.moveTask(parentId,childId));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.updateTask(parentId,tasks[1]));
        parent.durationMinutes=1440; parent.trade="泥瓦工";
        db.updateTask(parentId,parent,std::nullopt,true);
        tasks=db.tasks();
        QCOMPARE(tasks[1].durationMinutes,720); QCOMPARE(tasks[2].durationMinutes,720);
        QCOMPARE(tasks[1].trade,QStringLiteral("泥瓦工"));
        db.moveTask(secondId,std::nullopt,parentId);
        QVector<int> roots;
        for (const auto &task:db.tasks()) if (!task.parentId) roots.append(task.id);
        QCOMPARE(roots.first(),secondId);
        db.moveTask(secondId,parentId,childId);
        QVector<int> children;
        for (const auto &task:db.tasks()) if (task.parentId==parentId) children.append(task.id);
        QCOMPARE(children.first(),secondId);
        db.deleteTask(parentId); QVERIFY(db.tasks().isEmpty());
    }
    void eventsResourcesAndDependencies() {
        QTemporaryDir dir; QVERIFY(dir.isValid()); Database db(dir.filePath("schedule.db"));
        int crew=0,equipment=0;
        db.session([&](DatabaseSession &s){
            crew=s.execute("INSERT INTO resources(name,resource_type) VALUES('班组','crew')").lastInsertId().toInt();
            equipment=s.execute("INSERT INTO resources(name,resource_type) VALUES('设备','equipment')").lastInsertId().toInt();
        });
        Activity a; a.name="任务";
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.addTask(a,{crew}));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.addTask(a,{999}));
        QCOMPARE(db.tasks().size(),0);
        int first=db.addTask(a,{equipment,equipment});
        a.name="事件"; a.type=ActivityType::Milestone; a.eventStatus=EventStatus::Occurred;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.addTask(a));
        a.eventTime=civil(QDate(2026,11,3),QTime(9,0)); a.noisy=true;
        int event=db.addTask(a);
        auto stored=db.tasks().last(); QCOMPARE(stored.durationMinutes,0); QVERIFY(!stored.noisy); QCOMPARE(stored.eventTime,a.eventTime);
        Dependency d{first,event,2,LagCalendar::Workday};
        int relation=db.addDependency(d);
        QCOMPARE(db.dependencies().first().calendar,LagCalendar::Workday);
        d.category="inspection"; db.updateDependency(relation,d);
        QCOMPARE(db.dependencies().first().category,QStringLiteral("inspection"));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.moveTask(event,first));
        d.lagDays=-1; QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.addDependency(d));
        db.deleteDependencies({relation}); QVERIFY(db.dependencies().isEmpty());
        db.session([&](DatabaseSession &s){QCOMPARE(s.rows("SELECT * FROM task_resource_demands").size(),1);});
        db.deleteTask(first);
        db.session([&](DatabaseSession &s){QVERIFY(s.rows("SELECT * FROM task_resource_demands").isEmpty());});
    }
    void splitAndFlowMatchWorkfacesAndPreserveExistingChildren() {
        QTemporaryDir dir; Database db(dir.filePath("schedule.db"));
        auto faces=workfaceSplits(db,4,300);
        Activity task;
        task.name="钢筋"; const int first=db.addTask(task,{faces[1].workfaceId});
        task.name="验收"; const int second=db.addTask(task);
        auto sharedSteel=faces[1];
        sharedSteel.durationMinutes=420;
        const auto steel=db.splitTaskByWorkfaces(first,{faces[0],sharedSteel,faces[2]});
        const auto inspections=db.splitTaskByWorkfaces(second,{faces[1],faces[0],faces[3]});
        QVERIFY(db.splitTaskByWorkfaces(first,{faces[1]}).isEmpty());
        QCOMPARE(db.task(steel[1])->durationMinutes,420);
        QCOMPARE(db.task(steel[0])->resources.size(),1);
        QCOMPARE(db.task(steel[0])->resources.first().id,faces[0].workfaceId);
        QCOMPARE(db.task(first)->durationMinutes,1020);
        auto editedChild=*db.task(steel[0]);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,db.updateTask(steel[0],editedChild,QVector<int>{}));
        auto editedSummary=*db.task(first);
        editedSummary.durationMinutes=480;
        Resource equipment;
        equipment.name="钢筋设备";
        equipment.type=ResourceType::Equipment;
        const int equipmentId=db.addResource(equipment);
        editedSummary.notes="同步备注";
        db.updateTask(first,editedSummary,QVector<int>{equipmentId});
        QCOMPARE(db.task(first)->durationMinutes,480);
        for (qsizetype i=0;i<steel.size();++i) {
            const auto child=db.task(steel[i]);
            QCOMPARE(child->durationMinutes,160);
            QCOMPARE(child->notes,editedSummary.notes);
            QCOMPARE(child->resources.size(),2);
            QCOMPARE(child->resources[0].id,faces[i].workfaceId);
            QCOMPARE(child->resources[1].id,equipmentId);
        }

        QCOMPARE(db.flowSummaries().size(),2);
        const auto preview=db.previewWorkfaceFlow(first,second);
        QCOMPARE(preview.size(),4);
        QCOMPARE(preview[0].predecessor,std::optional<int>(steel[0]));
        QCOMPARE(preview[0].successor,std::optional<int>(inspections[1]));
        QVERIFY(!preview[2].successor);
        QVERIFY(!preview[3].predecessor);
        db.addDependency({inspections[0],steel[1]});
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,db.createFlowRelations(first,second,2));
        QCOMPARE(db.dependencies().size(),1);
        db.deleteDependencies({db.dependencies().first().id});
        auto flow=db.createFlowRelations(first,second,2);
        QCOMPARE(flow.size(),2);
        QCOMPARE(db.createFlowRelations(first,second,2),flow);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,db.createFlowRelations(first,second,3));
        QCOMPARE(db.flowDependencyIds(flow.first()),flow);
        const auto added=db.splitTaskByWorkfaces(first,{faces[3]});
        QCOMPARE(added.size(),1);
        QCOMPARE(db.createFlowRelations(first,second,2).size(),3);
        const int manual=db.addDependency({steel[0],inspections[0]});
        const auto generated=db.flowDependencyIds(flow.first());
        QCOMPARE(generated.size(),3);
        QVERIFY(!generated.contains(manual));

        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,db.splitTaskByWorkfaces(steel[0],{faces[3]}));
        QVERIFY(db.directChildren(steel[0]).isEmpty());
    }
    void workfaceSequenceRollsBackOnCycleAndCanBeRetried() {
        QTemporaryDir dir;
        Database db(dir.filePath("schedule.db"));
        Activity task;
        task.name = "钢筋";
        const int summary = db.addTask(task);
        const auto faces = workfaceSplits(db,3,480);
        const auto children = db.splitTaskByWorkfaces(summary,{faces[2],faces[0],faces[1]});
        const int reverse = db.addDependency({children[2],children[0]});
        Dependency rule;
        rule.lagDays = 0.5;
        rule.calendar = LagCalendar::Workday;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,db.addWorkfaceSequence(rule,summary,children));
        QCOMPARE(db.dependencies().size(),1);
        QCOMPARE(db.dependencies().first().id,reverse);

        db.deleteDependencies({reverse});
        QCOMPARE(db.addWorkfaceSequence(rule,summary,children),2);
        QCOMPARE(db.addWorkfaceSequence(rule,summary,children),0);
        const auto relations = db.dependencies();
        QCOMPARE(relations.size(),2);
        for (int i=0;i<2;++i) {
            QCOMPARE(relations[i].predecessor,children[i]);
            QCOMPARE(relations[i].successor,children[i+1]);
            QCOMPARE(relations[i].lagDays,rule.lagDays);
            QCOMPARE(relations[i].calendar,rule.calendar);
        }
    }
    void splittingLinkedTaskMovesManualConstraintsToChildren() {
        QTemporaryDir dir;
        Database db(dir.filePath("schedule.db"));
        auto faces=workfaceSplits(db,3,480);
        Activity task;
        task.type=ActivityType::Waiting;
        task.name="前道工序";
        const int before=db.addTask(task);
        task.name="待拆分工序";
        const int parent=db.addTask(task,{faces[0].workfaceId});
        task.name="后道工序";
        const int after=db.addTask(task);
        Dependency incoming{before,parent,2,LagCalendar::Workday};
        incoming.category="handover";
        const int incomingId=db.addDependency(incoming);
        const int outgoingId=db.addDependency({parent,after,1});

        auto invalid=faces[1];
        invalid.durationMinutes=4;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,db.splitTaskByWorkfaces(parent,{faces[0],invalid}));
        QVERIFY(db.directChildren(parent).isEmpty());
        QCOMPARE(db.dependencies().first().successor,parent);

        const auto children=db.splitTaskByWorkfaces(parent,{faces[1],faces[0]});
        QCOMPARE(children.size(),2);
        QCOMPARE(db.splitTaskByWorkfaces(parent,{faces[2]}).size(),1);
        const auto relations=db.dependencies();
        QCOMPARE(relations.size(),2);
        QCOMPARE(relations[0].id,incomingId);
        QCOMPARE(relations[0].predecessor,before);
        QCOMPARE(relations[0].successor,children.first());
        QCOMPARE(relations[0].lagDays,2.0);
        QCOMPARE(relations[0].calendar,LagCalendar::Workday);
        QCOMPARE(relations[0].category,QStringLiteral("handover"));
        QCOMPARE(relations[1].id,outgoingId);
        QCOMPARE(relations[1].predecessor,children.last());
        QCOMPARE(relations[1].successor,after);
        QCOMPARE(relations[1].lagDays,1.0);
        const auto result=SchedulingEngine::calculate({db.tasks(),relations,civil(QDate(2026,11,2),QTime(8,0)),{},db.resources()});
        QVERIFY(result.isComplete());
    }
    void resourcePersistenceFeedsTypedEngine() {
        QTemporaryDir dir;QVERIFY(dir.isValid());Database db(dir.filePath("schedule.db"));
        Resource crew;crew.name=" 泥瓦班 ";crew.type=ResourceType::Crew;crew.skills={"泥瓦工","泥瓦工"};
        const int crewId=db.addResource(crew);
        auto crews=db.resources(ResourceType::Crew);QCOMPARE(crews.size(),1);QCOMPARE(crews.first().name,QStringLiteral("泥瓦班"));QCOMPARE(crews.first().skills.size(),1);
        crew.skills={"未知工种"};QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.updateResource(crewId,crew));
        QCOMPARE(db.resources(ResourceType::Crew).first().skills,QStringList{"泥瓦工"});
        db.saveCrewCalendarExceptions(crewId,{QDate(2026,11,2),QDate(2026,11,2)},false,"班组休息");
        Resource equipment;equipment.name="设备";equipment.type=ResourceType::Equipment;int equipmentId=db.addResource(equipment);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.saveCrewCalendarExceptions(equipmentId,{QDate(2026,11,2)},false));
        Activity a;a.name="施工";a.trade="泥瓦工";int id=db.addTask(a,{equipmentId});
        auto tasks=db.tasks();QCOMPARE(tasks.first().resources.first().id,equipmentId);QVERIFY(tasks.first().crewRequired);
        ScheduleModel model{tasks,{},civil(QDate(2026,11,2),QTime(8,0)),{},db.resources()};
        auto result=SchedulingEngine::calculate(model);
        QVERIFY(result.isComplete());QCOMPARE(result.crewAssignments[id],crewId);QCOMPARE(result.dates[id].start.date(),QDate(2026,11,3));
        StoredScheduleResult stored;stored.dates=result.dates[id];stored.crewId=crewId;stored.reason=result.reasons[id];
        int run=db.saveSchedule({{id,stored}},"资源排程");
        tasks=db.tasks(run);QVERIFY(tasks.first().previousDates.has_value());QCOMPARE(tasks.first().previousCrewId.value(),crewId);QCOMPARE(tasks.first().assignedCrew->name,QStringLiteral("泥瓦班"));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.tasks(999));
        db.deleteCrewCalendarExceptions(crewId,{QDate(2026,11,2)});QVERIFY(db.resources(ResourceType::Crew).first().availabilityExceptions.isEmpty());
        db.deleteResource(crewId);QVERIFY(!db.scheduleResults(run)[id].crewId.has_value());QVERIFY(!db.tasks().first().assignedCrew.has_value());
        auto pending=SchedulingEngine::calculate(ScheduleModel{db.tasks(),{},model.projectStart,{},db.resources()});
        QVERIFY(!pending.isComplete());QVERIFY(pending.pendingTaskIds.contains(id));
    }
    void workflowStorageMatchesReference() {
        QTemporaryDir dir;QVERIFY(dir.isValid());Database db(dir.filePath("schedule.db"));
        auto p=db.projectSettings();p.planName="对照计划";p.projectStart=QDate(2026,9,7);p.workSessions="06:00-10:00,14:00-18:00";p.overtimeHoliday=true;db.updateSettings(p);
        db.saveCalendarException(QDate(2026,9,8),false,"节日");db.addTrade("抹灰工","#aabbcc");
        Resource crew;crew.name="施工班";crew.type=ResourceType::Crew;crew.skills={"抹灰工"};db.addResource(crew);
        int first=db.addProcessTemplate({0,"地坪作业","抹灰工"});
        WorkTemplateStep step;step.templateId=first;step.name="材料到场";step.type=ActivityType::Milestone;step.role=StepRole::Prerequisite;step.durationMinutes=0;step.eventStatus=EventStatus::Pending;int event=db.addWorkTemplateStep(step);
        step={};step.templateId=first;step.name="施工";step.defaultTrade="抹灰工";step.durationMinutes=360;int work=db.addWorkTemplateStep(step);
        step={};step.templateId=first;step.name="养护";step.type=ActivityType::Waiting;step.role=StepRole::Postcondition;step.durationMinutes=120;step.calendar=CalendarType::Elapsed;int wait=db.addWorkTemplateStep(step);
        int rule=db.addWorkTemplateStepDependency(first,{event,work,1});db.addWorkTemplateStepDependency(first,{work,wait,0,LagCalendar::Workday});
        int second=db.addProcessTemplate({0,"验收作业"});step={};step.templateId=second;step.name="验收";step.type=ActivityType::Inspection;step.durationMinutes=30;db.addWorkTemplateStep(step);
        int root=db.createWorkTemplateInstance(first,"一层地坪");db.createWorkTemplateInstance(second,"一层验收");db.addProcessTemplateDependency({first,second,2});db.syncProcessTemplateDependencies();db.syncWorkTemplateDependencies();
        db.deleteWorkTemplateStepDependency(rule);db.addWorkTemplateStepDependency(first,{event,work,2,LagCalendar::Workday});db.syncWorkTemplateDependencies();
        QMap<int,int> children;for(const auto &t:db.directChildren(root))children[*t.workTemplateStepId]=t.id;
        for(const auto &d:db.dependencies())if(d.predecessor==children[event])db.deleteDependencies({d.id});
        db.addDependency({children[event],children[work]});db.syncWorkTemplateDependencies();
        int a=db.addPathNode({0,"卸货区",PathNodeType::Loading}),b=db.addPathNode({0,"货梯口",PathNodeType::Elevator}),c=db.addPathNode({0,"房间A",PathNodeType::Workface});
        PathSegment segment;segment.name="卸货区至货梯";segment.fromNodeId=a;segment.toNodeId=b;segment.travelMinutes=15;int one=db.addPathSegment(segment);
        segment.name="货梯至房间A";segment.fromNodeId=b;segment.toNodeId=c;segment.travelMinutes=10;int two=db.addPathSegment(segment);
        db.savePathSegmentCalendarException(one,QDate(2026,9,9),false,"封路");int route=db.addRouteTemplate({0,"运输路线","抹灰工"});db.addRouteTemplateStep({0,route,one});db.addRouteTemplateStep({0,route,two});db.createRouteInstance(route,"材料运输");db.updateTrade("抹灰工","粉刷工","#112233");
        auto expected=QJsonDocument::fromJson(read(QStringLiteral(FIXTURE_DIR)+"/workflow.json")).object();
        expectFinishToStartRelations(expected);sortExpectedRows(expected);auto actual=snapshot(db);
        for(const auto &name:expected.keys())QCOMPARE(actual[name],expected[name]);QCOMPARE(actual.keys(),expected.keys());
    }
};
QTEST_GUILESS_MAIN(DatabaseTests)
#include "database_tests.moc"
