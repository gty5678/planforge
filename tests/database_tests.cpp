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
            // Names originate from SQLite schema, quote as identifiers.
            auto escaped=name; escaped.replace('"',"\"\""); escaped='"'+escaped+'"';
            QJsonObject columns;
            for (const auto &c:s.rows("PRAGMA table_info("+escaped+")")) {
                // Compare every reference field; the native work-ledger extension
                // has dedicated migration and round-trip tests below.
                if(name=="task_schedule_results" && c["name"].toString()=="productive_intervals")continue;
                columns[c["name"].toString()]=QJsonObject{{"type",c["type"].toString()},{"notnull",c["notnull"].toInt()},
                    {"default",c["dflt_value"].isNull()?QJsonValue(QJsonValue::Null):QJsonValue(c["dflt_value"].toString())},{"pk",c["pk"].toInt()}};
            }
            QVector<QJsonObject> rows;
            for (auto row:s.rows("SELECT * FROM "+escaped)) {
                row.remove("created_at"); row.remove("updated_at");
                if(name=="task_schedule_results")row.remove("productive_intervals");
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
}
class DatabaseTests: public QObject {
    Q_OBJECT
private slots:
    void editingOneSegmentUpdatesDisplayedSummaryTotal() {
        QTemporaryDir dir;Database db(dir.filePath("schedule.db"));Activity summary;summary.name="卫生间反梁";summary.durationMinutes=960;int parent=db.addTask(summary);auto segments=db.splitTask(parent,4);auto first=*db.task(segments.first());first.durationMinutes=120;db.updateTask(first.id,first);QCOMPARE(db.task(parent)->durationMinutes,840);QCOMPARE(db.tasks().first().durationMinutes,840);
        auto renamed=*db.task(parent);renamed.name="反梁（改名）";db.updateTask(parent,renamed);auto children=db.directChildren(parent);QCOMPARE(children.size(),4);QCOMPARE(children[0].durationMinutes,120);for(int i=1;i<4;++i)QCOMPARE(children[i].durationMinutes,240);
    }
    void crewCalendarBatchRollsBackIfAnyDateIsInvalid() {
        QTemporaryDir dir;Database db(dir.filePath("schedule.db"));Resource crew;crew.name="批量日历事务";crew.type=ResourceType::Crew;int id=db.addResource(crew);db.saveCrewCalendarExceptions(id,{QDate(2026,11,2),QDate(2026,11,3)},false,"原说明");
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.saveCrewCalendarExceptions(id,{QDate(2026,11,2),QDate(2026,11,4),QDate()},true,"不应部分保存"));auto rows=db.crewCalendarExceptions(id);QCOMPARE(rows.size(),2);for(const auto &entry:rows){QVERIFY(!entry.working);QCOMPARE(entry.name,QStringLiteral("原说明"));}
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
        sortExpectedRows(expected);
        auto actual=snapshot(db);
        for (const auto &name:expected.keys()) QCOMPARE(actual[name],expected[name]);
        QCOMPARE(actual.keys(),expected.keys());
        Database reopened(path);
        QCOMPARE(snapshot(reopened),actual);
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
        Dependency d{first,event,RelationType::FF,2,LagCalendar::Workday};
        int relation=db.addDependency(d);
        QCOMPARE(db.dependencies().first().calendar,LagCalendar::Workday);
        d.type=RelationType::SF; d.category="inspection"; db.updateDependency(relation,d);
        QCOMPARE(db.dependencies().first().type,RelationType::SF);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.moveTask(event,first));
        d.lagDays=-1; QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.addDependency(d));
        db.deleteDependencies({relation}); QVERIFY(db.dependencies().isEmpty());
        db.session([&](DatabaseSession &s){QCOMPARE(s.rows("SELECT * FROM task_resource_demands").size(),1);});
        db.deleteTask(first);
        db.session([&](DatabaseSession &s){QVERIFY(s.rows("SELECT * FROM task_resource_demands").isEmpty());});
    }
    void splitAndFlowPreserveConstraints() {
        QTemporaryDir dir; QVERIFY(dir.isValid()); Database db(dir.filePath("schedule.db"));
        Activity a; a.name="前置"; int externalBefore=db.addTask(a);
        a.name="工序A"; a.durationMinutes=4800; int first=db.addTask(a);
        a.name="工序B"; int second=db.addTask(a);
        a.name="后置"; int externalAfter=db.addTask(a);
        db.addDependency({externalBefore,first,RelationType::SS,2,LagCalendar::Workday});
        db.addDependency({first,externalAfter,RelationType::FF,3,LagCalendar::CalendarDay});
        auto before=db.splitTask(first,16);
        QCOMPARE(before.size(),16);
        for (const auto &task:db.tasks()) if (task.parentId==first) QCOMPARE(task.durationMinutes,300);
        auto relations=db.dependencies(); QCOMPARE(relations.size(),2);
        QCOMPARE(relations[0].successor,before.first()); QCOMPARE(relations[0].type,RelationType::SS);
        QCOMPARE(relations[1].predecessor,before.last()); QCOMPARE(relations[1].lagDays,3);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.splitTask(first,2));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.splitTask(second,1000));
        auto after=db.splitTask(second,16);
        int existing=db.addDependency({before.first(),after.first(),RelationType::FS,2,LagCalendar::CalendarDay});
        auto flow=db.createFlowRelations(first,second,2);
        QCOMPARE(flow.size(),16); QCOMPARE(db.dependencies().size(),18);
        QCOMPARE(flow.first(),existing);
        QCOMPARE(db.flowDependencyIds(flow.first()),flow);
        QCOMPARE(db.flowSummaries().size(),2);
        QCOMPARE(db.directChildren(first).size(),16);
        QVERIFY(db.task(first).has_value());QVERIFY(!db.task(999).has_value());
        QCOMPARE(db.leafTasks().size(),34);
        relations=db.dependencies();
        for (int i=0;i<16;++i) {
            QCOMPARE(relations[i+2].predecessor,before[i]); QCOMPARE(relations[i+2].successor,after[i]);
            QCOMPARE(relations[i+2].calendar,LagCalendar::CalendarDay);
        }
        QCOMPARE(db.createFlowRelations(first,second,2),flow);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.createFlowRelations(first,second,3));
        QCOMPARE(db.dependencies().size(),18);
        db.deleteDependencies(flow); QCOMPARE(db.dependencies().size(),2);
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
        int rule=db.addWorkTemplateStepDependency(first,{event,work,RelationType::FS,1});db.addWorkTemplateStepDependency(first,{work,wait,RelationType::SS,0,LagCalendar::Workday});
        int second=db.addProcessTemplate({0,"验收作业"});step={};step.templateId=second;step.name="验收";step.type=ActivityType::Inspection;step.durationMinutes=30;db.addWorkTemplateStep(step);
        int root=db.createWorkTemplateInstance(first,"一层地坪");db.createWorkTemplateInstance(second,"一层验收");db.addProcessTemplateDependency({first,second,RelationType::FS,2});db.syncProcessTemplateDependencies();db.syncWorkTemplateDependencies();
        db.deleteWorkTemplateStepDependency(rule);db.addWorkTemplateStepDependency(first,{event,work,RelationType::SS,2,LagCalendar::Workday});db.syncWorkTemplateDependencies();
        QMap<int,int> children;for(const auto &t:db.directChildren(root))children[*t.workTemplateStepId]=t.id;
        for(const auto &d:db.dependencies())if(d.predecessor==children[event])db.deleteDependencies({d.id});
        db.addDependency({children[event],children[work],RelationType::FF});db.syncWorkTemplateDependencies();
        int a=db.addPathNode({0,"卸货区",PathNodeType::Loading}),b=db.addPathNode({0,"货梯口",PathNodeType::Elevator}),c=db.addPathNode({0,"房间A",PathNodeType::Workface});
        PathSegment segment;segment.name="卸货区至货梯";segment.fromNodeId=a;segment.toNodeId=b;segment.travelMinutes=15;int one=db.addPathSegment(segment);
        segment.name="货梯至房间A";segment.fromNodeId=b;segment.toNodeId=c;segment.travelMinutes=10;int two=db.addPathSegment(segment);
        db.savePathSegmentCalendarException(one,QDate(2026,9,9),false,"封路");int route=db.addRouteTemplate({0,"运输路线","抹灰工"});db.addRouteTemplateStep({0,route,one});db.addRouteTemplateStep({0,route,two});db.createRouteInstance(route,"材料运输");db.updateTrade("抹灰工","粉刷工","#112233");
        auto expected=QJsonDocument::fromJson(read(QStringLiteral(FIXTURE_DIR)+"/workflow.json")).object();sortExpectedRows(expected);auto actual=snapshot(db);
        for(const auto &name:expected.keys())QCOMPARE(actual[name],expected[name]);QCOMPARE(actual.keys(),expected.keys());
    }
};
QTEST_GUILESS_MAIN(DatabaseTests)
#include "database_tests.moc"
