#include "workface_fixtures.h"
#include <QtTest>
#include <QTemporaryDir>
#include "planforge/application.h"
#include "planforge/result_codec.h"
using namespace pf;
namespace {
struct Fixture {QTemporaryDir directory;Database db{directory.filePath("schedule.db")};};
int task(Database &db,QString name,int minutes=480,std::optional<int> parent=std::nullopt) {Activity activity;activity.name=name;activity.durationMinutes=minutes;activity.parentId=parent;return db.addTask(activity);}
int resource(Database &db,QString name,ResourceType type,QStringList skills={}) {Resource r;r.name=name;r.type=type;r.skills=skills;return db.addResource(r);}
Resource getResource(Database &db,int id){for(auto value:db.resources())if(value.id==id)return value;throw std::logic_error("test resource missing");}
QSet<int> resourceIds(const QVector<Resource> &values){QSet<int> ids;for(auto value:values)ids.insert(value.id);return ids;}
Dependency getDependency(Database &db,int id){for(auto value:db.dependencies())if(value.id==id)return value;throw std::logic_error("test dependency missing");}
}
class DatabaseContractTests:public QObject {
    Q_OBJECT
private slots:
    void resultSnapshotSurvivesEditingAndReopening(){
        Fixture fixture;
        auto &db=fixture.db;
        int id=task(db,"现场记录");
        ActivityExecution x;x.status=ExecutionStatus::Suspended;
        x.actualStart=civil(QDate(2026,10,2),QTime(9,0));
        db.saveExecution(id,x);
        auto saved=SchedulingService(db).recalculate();
        QCOMPARE(saved.result.status,ScheduleStatus::Partial);
        auto loaded=Database(db.path()).loadSchedule(saved.runId);
        QVERIFY(!loaded.stale && !loaded.legacy);
        QCOMPARE(encodeSchedule(loaded),encodeSchedule(saved.result));
        db.saveExecution(id,{});
        auto historical=db.loadSchedule();
        QVERIFY(historical.stale);
        QCOMPARE(historical.actuals[id].status,ExecutionStatus::Suspended);
        QCOMPARE(historical.conflicts[id].first().code,"RESUME_UNKNOWN");
        auto next=SchedulingService(db).recalculate();
        QVERIFY(next.runId!=saved.runId);
        QVERIFY(!db.loadSchedule().stale);
        QVERIFY(db.loadSchedule(saved.runId).stale);
        db.session([&](DatabaseSession &s){s.execute("UPDATE schedule_audit SET result_v1=? WHERE run_id=?",
                                                    {QByteArray("invalid"),next.runId});});
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,db.loadSchedule());
    }
    void cancelledAndRejectedRunsKeepPreviousVersion(){
        Fixture fixture;int id=task(fixture.db,"实绩与原子性");auto first=SchedulingService(fixture.db).recalculate();QVERIFY(first.runId>0);
        std::atomic_bool cancel=true;auto cancelled=SchedulingService(fixture.db).recalculate(std::nullopt,&cancel);
        QCOMPARE(cancelled.result.status,ScheduleStatus::Cancelled);QCOMPARE(fixture.db.currentScheduleRunId().value(),first.runId);
        ActivityExecution facts;facts.status=ExecutionStatus::NotStarted;fixture.db.saveExecution(id,facts);
        fixture.db.session([](DatabaseSession &session){session.execute("CREATE TRIGGER fail_audit BEFORE INSERT ON schedule_audit BEGIN SELECT RAISE(ABORT,'rollback'); END");});
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,SchedulingService(fixture.db).recalculate());
        QCOMPARE(fixture.db.currentScheduleRunId().value(),first.runId);QCOMPARE(fixture.db.scheduleRuns().size(),1);
        QCOMPARE(fixture.db.task(id)->execution.status,ExecutionStatus::NotStarted);
        QCOMPARE(fixture.db.scheduleResults()[id].executionStatus.value(),ExecutionStatus::Unknown);
    }
    void legacyRowsDecodeIntoTypedDomainValues() {
        Fixture f;f.db.session([](DatabaseSession &s){s.execute("INSERT INTO resources(id,name,resource_type) VALUES(3,'通道','access')");s.execute("INSERT INTO tasks(id,name,duration,duration_days,duration_minutes,task_type,calendar_type) VALUES(7,'运输',1,0.1875,90,'logistics','elapsed')");s.execute("INSERT INTO task_resource_demands(task_id,resource_id,demand_amount) VALUES(7,3,1)");});auto activity=*f.db.task(7);QCOMPARE(activity.type,ActivityType::Logistics);QCOMPARE(activity.durationMinutes,90);QCOMPARE(activity.calendar,CalendarType::Elapsed);QCOMPARE(activity.resources.size(),1);QCOMPARE(activity.resources[0].type,ResourceType::Access);int successor=task(f.db,"后续");int relation=f.db.addDependency({7,successor,1.5,LagCalendar::Workday});auto dependency=getDependency(f.db,relation);QCOMPARE(dependency.lagDays,1.5);QCOMPARE(dependency.calendar,LagCalendar::Workday);
    }
    void workLedgerIsVersionedNullableAndPreservesSeconds() {
        Fixture f;int id=task(f.db,"有精确工作记录的任务");StoredScheduleResult r;r.dates=Span{civil(QDate(2026,11,2),QTime(8,0,0,123)),civil(QDate(2026,11,3),QTime(9,0,0,456))};auto originalDates=*r.dates;QVector<Span> ledger{{civil(QDate(2026,11,2),QTime(8,0,0,123)),civil(QDate(2026,11,2),QTime(8,0,36,789))},{civil(QDate(2026,11,3),QTime(8,0)),civil(QDate(2026,11,3),QTime(9,0))}};r.productiveIntervals=ledger;int first=f.db.saveSchedule({{id,r}},"精确时段");r.productiveIntervals.reset();int unknown=f.db.saveSchedule({{id,r}},"旧格式无时段");r.productiveIntervals=QVector<Span>{};int empty=f.db.saveSchedule({{id,r}},"已知空时段");Database reopened(f.db.path());auto stored=reopened.scheduleResults(first)[id];QVERIFY(stored.productiveIntervals);QCOMPARE(stored.dates->start,originalDates.start);QCOMPARE(stored.dates->finish,originalDates.finish);QCOMPARE(stored.productiveIntervals->size(),2);for(int i=0;i<2;++i){QCOMPARE((*stored.productiveIntervals)[i].start,ledger[i].start);QCOMPARE((*stored.productiveIntervals)[i].finish,ledger[i].finish);}QVERIFY(!reopened.scheduleResults(unknown)[id].productiveIntervals);QVERIFY(reopened.scheduleResults(empty)[id].productiveIntervals);QVERIFY(reopened.scheduleResults(empty)[id].productiveIntervals->isEmpty());QVERIFY(reopened.tasks(first)[0].previousProductiveIntervals);
        r.productiveIntervals=QVector<Span>{{ledger[0].finish,ledger[0].start}};QVERIFY_THROWS_EXCEPTION(std::invalid_argument, reopened.saveSchedule({{id,r}},"非法时段"));QCOMPARE(reopened.scheduleRuns().size(),3);QCOMPARE(reopened.currentScheduleRunId().value(),empty);reopened.session([&](DatabaseSession &s){s.execute("UPDATE task_schedule_results SET productive_intervals='not-json' WHERE run_id=?",{first});});QVERIFY_THROWS_EXCEPTION(std::runtime_error, reopened.scheduleResults(first));
    }
    void eventsAndBusinessRelationMetadata() {
        Fixture f;Activity event;event.name="验收通过";event.type=ActivityType::Milestone;event.durationMinutes=0;event.eventStatus=EventStatus::Occurred;event.eventTime=civil(QDate(2026,9,8),QTime(14,30));int before=f.db.addTask(event),after=task(f.db,"封板");auto loaded=*f.db.task(before);QCOMPARE(loaded.eventStatus,EventStatus::Occurred);QCOMPARE(loaded.eventTime,event.eventTime);
        Dependency d{before,after,2,LagCalendar::Workday,"inspection"};int id=f.db.addDependency(d);auto relation=getDependency(f.db,id);QCOMPARE(relation.calendar,LagCalendar::Workday);QCOMPARE(relation.category,QStringLiteral("inspection"));bool temporal=false,state=false;for(const auto &row:f.db.constraintOverview()){temporal|=row.kind=="temporal" && row.category=="inspection";state|=row.kind=="state" && row.subject=="验收通过";}QVERIFY(temporal);QVERIFY(state);
        int third=task(f.db,"第三道工序");d.successor=third;d.lagDays=5;f.db.updateDependency(id,d);relation=getDependency(f.db,id);QCOMPARE(relation.successor,third);QCOMPARE(relation.lagDays,5.0);f.db.deleteTask(before);QVERIFY(f.db.dependencies().isEmpty());
    }
    void resourcePartitionsSkillsAndDeleteCascades() {
        Fixture f;int workface=resource(f.db,"3层A区",ResourceType::Workface),access=resource(f.db,"东侧通道",ResourceType::Access),crew=resource(f.db,"安装一班",ResourceType::Crew,{"水电工","安装工"}),equipment=resource(f.db,"施工升降机",ResourceType::Equipment),inspector=resource(f.db,"质量员",ResourceType::Inspector);
        QCOMPARE(resourceIds(f.db.spatialObjects()),(QSet<int>{workface,access}));QCOMPARE(resourceIds(f.db.operationalResources()),(QSet<int>{crew,equipment,inspector}));
        auto skills=getResource(f.db,crew).skills;QCOMPARE(QSet<QString>(skills.cbegin(),skills.cend()),(QSet<QString>{"水电工","安装工"}));Activity activity;activity.name="A区砌墙";activity.trade="泥瓦工";int id=f.db.addTask(activity,{workface,equipment});QCOMPARE(resourceIds(f.db.task(id)->resources),(QSet<int>{workface,equipment}));f.db.deleteResource(equipment);QCOMPARE(resourceIds(f.db.task(id)->resources),(QSet<int>{workface}));
        f.db.saveCrewCalendarExceptions(crew,{QDate(2026,9,9)},false,"班组请假");auto exceptions=f.db.crewCalendarExceptions(crew);QCOMPARE(exceptions.size(),1);QCOMPARE(exceptions[0].date,QDate(2026,9,9));QVERIFY(!exceptions[0].working);QCOMPARE(exceptions[0].name,QStringLiteral("班组请假"));QCOMPARE(getResource(f.db,crew).availabilityExceptions,(QMap<QDate,bool>{{QDate(2026,9,9),false}}));f.db.deleteResource(crew);QVERIFY(f.db.crewCalendarExceptions(crew).isEmpty());f.db.session([&](DatabaseSession &s){QVERIFY(s.rows("SELECT * FROM crew_skills WHERE resource_id=?",{crew}).isEmpty());});
    }
    void dynamicPathMetadataAndCalendarReachScheduling() {
        Fixture f;Activity event;event.name="便道开放";event.type=ActivityType::Milestone;event.durationMinutes=0;int opened=f.db.addTask(event);event.name="便道拆除";int closed=f.db.addTask(event);int a=f.db.addPathNode({0,"入口"}),b=f.db.addPathNode({0,"作业区"});PathSegment segment;segment.name="临时便道兼作业面";segment.fromNodeId=a;segment.toNodeId=b;segment.isWorkface=true;segment.availableFrom=QDate(2026,9,8);segment.availableUntil=QDate(2026,9,30);segment.activationEventId=opened;segment.deactivationEventId=closed;int id=f.db.addPathSegment(segment);auto stored=f.db.pathSegments()[0];auto r=getResource(f.db,stored.resourceId);QVERIFY(r.isWorkface);QCOMPARE(r.activationEventId.value(),opened);QCOMPARE(r.deactivationEventId.value(),closed);QCOMPARE(r.availableFrom,segment.availableFrom);QCOMPARE(r.availableUntil,segment.availableUntil);
        Activity activity;activity.name="便道区域施工";activity.spatialOccupancy=SpatialOccupancy::Close;activity.trafficReduction=.5;int work=f.db.addTask(activity,{r.id});QCOMPARE(f.db.task(work)->spatialOccupancy,SpatialOccupancy::Close);QCOMPARE(f.db.task(work)->trafficReduction,.5);
        segment=stored;segment.activationEventId.reset();segment.deactivationEventId.reset();f.db.updatePathSegment(id,segment);f.db.savePathSegmentCalendarException(id,QDate(2026,9,10),false,"封路");QCOMPARE(getResource(f.db,r.id).availabilityExceptions.value(QDate(2026,9,10)),false);QCOMPARE(f.db.pathSegmentCalendarExceptions(id)[0].name,QStringLiteral("封路"));activity.type=ActivityType::Inspection;activity.name="通道检查";int inspection=f.db.addTask(activity,{r.id});auto calculated=SchedulingEngine::calculate(ScheduleModel{f.db.tasks(),{},civil(QDate(2026,9,10),QTime(8,0)),{},f.db.resources()});QCOMPARE(calculated.dates[inspection].start,civil(QDate(2026,9,11),QTime(8,0)));
    }
    void unclassifiedCrewAndPersistedAutomaticAssignment() {
        Fixture f;auto settings=f.db.projectSettings();settings.projectStart=QDate(2026,9,7);f.db.updateSettings(settings);int crew=resource(f.db,"待分类班组",ResourceType::Crew),id=task(f.db,"临时任务");auto pending=SchedulingService(f.db).recalculate();QVERIFY(!pending.result.dates.contains(id));QVERIFY(pending.result.reasons[id].contains("没有具备"));QVERIFY(getResource(f.db,crew).skills.isEmpty());auto classified=getResource(f.db,crew);classified.skills={"杂工"};f.db.updateResource(crew,classified);auto saved=SchedulingService(f.db).recalculate();QCOMPARE(saved.result.crewAssignments[id],crew);QCOMPARE(f.db.scheduleResults()[id].crewId.value(),crew);QCOMPARE(f.db.task(id)->assignedCrew->id,crew);QCOMPARE(f.db.task(id)->previousDates->start,civil(QDate(2026,9,7),QTime(8,0)));QVERIFY(f.db.task(id)->resources.isEmpty());
    }
    void historyMetadataSelectionAndResultIsolation() {
        Fixture f;int id=task(f.db,"主体施工");StoredScheduleResult r;r.dates=Span{civil(QDate(2026,9,7),QTime(8,0)),civil(QDate(2026,9,7),QTime(17,0))};r.reason="原计划";int first=f.db.saveSchedule({{id,r}},"方案 A","2026-09-06","stable");r.dates=Span{civil(QDate(2026,9,10),QTime(8,0)),civil(QDate(2026,9,10),QTime(17,0))};r.reason="当前预测";int second=f.db.saveSchedule({{id,r}},"方案 B","2026-09-09","fastest");QCOMPARE(f.db.currentScheduleRunId().value(),second);QCOMPARE(f.db.task(id)->previousDates->start,r.dates->start);QCOMPARE(f.db.tasks(first)[0].previousDates->start,civil(QDate(2026,9,7),QTime(8,0)));f.db.setCurrentScheduleRun(first);QCOMPARE(f.db.scheduleResults()[id].reason,QStringLiteral("原计划"));auto runs=f.db.scheduleRuns();QCOMPARE(runs.size(),2);QCOMPARE(runs[0]["name"].toString(),QStringLiteral("方案 B"));QCOMPARE(runs[0]["result_count"].toInt(),1);QCOMPARE(runs[0]["status_date"].toString(),QStringLiteral("2026-09-09"));QCOMPARE(runs[0]["optimization_goal"].toString(),QStringLiteral("fastest"));QCOMPARE(runs[1]["name"].toString(),QStringLiteral("方案 A"));
    }
    void fixedAvailabilityChoosesConfiguredAlternative() {
        Fixture f;auto settings=f.db.projectSettings();settings.projectStart=QDate(2026,9,7);f.db.updateSettings(settings);int a=f.db.addPathNode({0,"A"}),b=f.db.addPathNode({0,"B"});PathSegment s;s.name="主通道";s.fromNodeId=a;s.toNodeId=b;s.availableFrom=QDate(2026,9,10);int primary=f.db.addPathSegment(s);s.name="备用通道";s.availableFrom={};int fallback=f.db.addPathSegment(s);int alternative=f.db.addRouteTemplate({0,"备用路线"});f.db.addRouteTemplateStep({0,alternative,fallback});int route=f.db.addRouteTemplate({0,"首选路线","杂工",{},alternative});f.db.addRouteTemplateStep({0,route,primary});auto instance=f.db.createRouteInstance(route,"材料运输");auto child=*f.db.task(instance.children[0]);QCOMPARE(child.routeTemplateId.value(),alternative);QCOMPARE(child.resources[0].pathSegmentId.value(),fallback);
    }
    void nestedStartConstraintsPropagateAndClear() {
        Fixture f;int root=task(f.db,"3层施工",1920),child=task(f.db,"A区",960,root),grandchild=task(f.db,"A区砌墙",480,child),sibling=task(f.db,"B区砌墙",480,root);auto edit=*f.db.task(root);edit.earliestStart=civil(QDate(2026,9,15),QTime(8,0));f.db.updateTask(root,edit);for(int id:{child,grandchild,sibling})QCOMPARE(f.db.task(id)->earliestStart,edit.earliestStart);int added=task(f.db,"C区砌墙",480,root);QCOMPARE(f.db.task(added)->earliestStart,edit.earliestStart);int moved=task(f.db,"D区砌墙");f.db.moveTask(moved,root);QCOMPARE(f.db.task(moved)->earliestStart,edit.earliestStart);edit=*f.db.task(root);edit.earliestStart={};f.db.updateTask(root,edit);for(int id:{child,grandchild,sibling,added,moved})QVERIFY(!f.db.task(id)->earliestStart.isValid());
    }
    void splitInheritsNoiseTradeAndKeepsIndependentSegments() {
        Fixture f;Activity activity;activity.name="有噪音拆除";activity.durationMinutes=1920;activity.trade="泥瓦工";activity.noisy=true;int root=f.db.addTask(activity);auto segments=f.db.splitTaskByWorkfaces(root,workfaceSplits(f.db,4,480));QVERIFY(f.db.dependencies().isEmpty());for(int id:segments){auto child=*f.db.task(id);QVERIFY(child.noisy);QCOMPARE(child.trade,QStringLiteral("泥瓦工"));QCOMPARE(child.durationMinutes,480);}auto edit=*f.db.task(segments[0]);edit.trade="水电工";f.db.updateTask(edit.id,edit);QCOMPARE(f.db.task(edit.id)->trade,QStringLiteral("水电工"));edit=*f.db.task(root);edit.trade="安装工";f.db.updateTask(root,edit,std::nullopt,true);for(int id:segments)QCOMPARE(f.db.task(id)->trade,QStringLiteral("安装工"));
    }
    void legacyInternalChainRemovalIsSelective() {
        Fixture f;
        const int first=task(f.db,"砌墙",960),second=task(f.db,"抹灰",960);
        const QVector<int> left{task(f.db,"砌墙",480,first),task(f.db,"砌墙",480,first)};
        const QVector<int> right{task(f.db,"抹灰",480,second),task(f.db,"抹灰",480,second)};
        f.db.session([&](DatabaseSession &s){
            s.execute("UPDATE tasks SET name='砌墙（1段）' WHERE id=?",{left[0]});
            s.execute("UPDATE tasks SET name='砌墙（2段）' WHERE id=?",{left[1]});
            s.execute("UPDATE tasks SET name='抹灰（1段）' WHERE id=?",{right[0]});
            s.execute("UPDATE tasks SET name='抹灰（2段）' WHERE id=?",{right[1]});
        });
        const int internal=f.db.addDependency({left[0],left[1]});
        const int cross=f.db.addDependency({left[0],right[0]});
        const int withLag=f.db.addDependency({right[0],right[1],1});
        Database reopened(f.db.path());
        QSet<int> ids;
        for (auto relation:reopened.dependencies()) ids.insert(relation.id);
        QVERIFY(!ids.contains(internal));
        QVERIFY(ids.contains(cross));
        QVERIFY(ids.contains(withLag));
        QCOMPARE(reopened.task(left[0])->name,QStringLiteral("砌墙"));
        const int manual=reopened.addDependency({left[0],left[1]});
        Database reopenedAgain(f.db.path());
        QCOMPARE(getDependency(reopenedAgain,manual).id,manual);
    }
    void reopeningPreservesExplicitWorkdayLag() {
        Fixture f;int first=task(f.db,"养护前"),second=task(f.db,"养护后");int id=f.db.addDependency({first,second,7,LagCalendar::Workday});Database reopened(f.db.path());auto relation=getDependency(reopened,id);QCOMPARE(relation.calendar,LagCalendar::Workday);QCOMPARE(relation.lagDays,7.0);QCOMPARE(relation.predecessor,first);QCOMPARE(relation.successor,second);
    }
    void flowKeepsRealResourceGapsAndDeletesWholeGroup() {
        Fixture f;auto settings=f.db.projectSettings();settings.projectStart=QDate(2026,9,7);f.db.updateSettings(settings);resource(f.db,"砌墙班",ResourceType::Crew,{"杂工"});resource(f.db,"后续班",ResourceType::Crew,{"杂工"});int masonry=task(f.db,"砌墙",4800),followup=task(f.db,"后续工序",2400);auto splits=workfaceSplits(f.db,5,960);f.db.splitTaskByWorkfaces(masonry,splits);for(auto &split:splits)split.durationMinutes=480;f.db.splitTaskByWorkfaces(followup,splits);auto relations=f.db.createFlowRelations(masonry,followup,7);QCOMPARE(relations.size(),5);for(auto relation:f.db.dependencies())QCOMPARE(relation.calendar,LagCalendar::CalendarDay);SchedulingService(f.db).recalculate();auto children=f.db.directChildren(followup);WorkCalendar calendar;bool gap=false;for(int i=1;i<children.size();++i)gap|=children[i].previousDates->start>calendar.nextWorkTime(children[i-1].previousDates->finish);QVERIFY(gap);QCOMPARE(f.db.flowDependencyIds(relations[1]),relations);f.db.deleteDependencies(f.db.flowDependencyIds(relations[1]));QVERIFY(f.db.dependencies().isEmpty());
    }
    void oldSettingsAndRelationshipSchemaUpgrade() {
        QTemporaryDir directory;auto path=directory.filePath("old.db");{DatabaseSession session(path);session.execute("CREATE TABLE schedule_settings(id INTEGER PRIMARY KEY,plan_name TEXT NOT NULL,project_start TEXT NOT NULL)");session.execute("INSERT INTO schedule_settings VALUES(1,'旧计划','2026-09-01')");session.execute("CREATE TABLE dependencies(id INTEGER PRIMARY KEY,predecessor_id INTEGER NOT NULL,successor_id INTEGER NOT NULL,relation_type TEXT NOT NULL)");session.commit();}Database db(path);auto settings=db.projectSettings();QCOMPARE(settings.planName,QStringLiteral("旧计划"));QCOMPARE(settings.projectStart,QDate(2026,9,1));QVERIFY(!settings.weekendWorking);QVERIFY(!settings.ignoreNoiseRestrictions);QVERIFY(settings.autoRecalculate);QCOMPARE(settings.optimizationGoal,OptimizationGoal::Stable);db.session([&](DatabaseSession &s){QSet<QString> columns;for(auto row:s.rows("PRAGMA table_info(dependencies)"))columns.insert(row["name"].toString());QVERIFY(columns.contains("lag_days"));QVERIFY(columns.contains("lag_unit"));});
        settings.weekendWorking=true;settings.ignoreNoiseRestrictions=true;settings.workSessions="06:00-14:00,14:00-22:00";settings.requiredFinish=QDate(2027,1,31);settings.statusDate=QDate(2026,9,7);settings.optimizationGoal=OptimizationGoal::Continuity;settings.overtimeLunch=true;settings.overtimeNight=true;settings.overtimeHoliday=true;settings.crewMaxDailyHours=10;settings.crewMaxConsecutiveDays=5;settings.resourceLevelingMode=ResourceLevelingMode::AllowOverload;settings.autoRecalculate=false;db.updateSettings(settings);Database reopened(path);auto loaded=reopened.projectSettings();QVERIFY(loaded.weekendWorking);QVERIFY(loaded.ignoreNoiseRestrictions);QCOMPARE(loaded.workSessions,settings.workSessions);QCOMPARE(loaded.requiredFinish,settings.requiredFinish);QCOMPARE(loaded.statusDate,settings.statusDate);QCOMPARE(loaded.optimizationGoal,settings.optimizationGoal);QVERIFY(loaded.overtimeLunch && loaded.overtimeNight && loaded.overtimeHoliday);QCOMPARE(loaded.crewMaxDailyHours,10.0);QCOMPARE(loaded.crewMaxConsecutiveDays,5);QCOMPARE(loaded.resourceLevelingMode,settings.resourceLevelingMode);QVERIFY(!loaded.autoRecalculate);
    }
    void legacyResultsMigration_data() {
        QTest::addColumn<int>("scenario");QTest::newRow("complete-fields")<<0;QTest::newRow("reason-only")<<1;QTest::newRow("partial-span")<<2;QTest::newRow("empty-values")<<3;QTest::newRow("existing-current-history")<<4;QTest::newRow("history-without-current")<<5;
    }
    void legacyResultsMigration() {
        QFETCH(int,scenario);Fixture f;int id=task(f.db,"迁移任务"),crew=resource(f.db,"原班组",ResourceType::Crew,{"杂工"});std::optional<int> current;
        if(scenario==4 || scenario==5){StoredScheduleResult r;r.dates=Span{civil(QDate(2026,9,12),QTime(8,0)),civil(QDate(2026,9,12),QTime(17,0))};r.reason="已有版本";current=f.db.saveSchedule({{id,r}},"已发布当前计划");if(scenario==5){f.db.session([](DatabaseSession &s){s.execute("UPDATE schedule_runs SET is_current=0");});current.reset();}}
        f.db.session([&](DatabaseSession &s){s.execute("ALTER TABLE tasks ADD COLUMN schedule_reason TEXT NOT NULL DEFAULT ''");if(scenario!=1){s.execute("ALTER TABLE tasks ADD COLUMN calculated_start TEXT");s.execute("ALTER TABLE tasks ADD COLUMN calculated_finish TEXT");s.execute("ALTER TABLE tasks ADD COLUMN calculated_crew_id INTEGER");}if(scenario!=3){s.execute("UPDATE tasks SET schedule_reason='旧版结果' WHERE id=?",{id});if(scenario!=1)s.execute("UPDATE tasks SET calculated_start='2026-09-07T08:00',calculated_finish=?,calculated_crew_id=? WHERE id=?",{scenario==2?QVariant(QMetaType::fromType<QString>()):QVariant("2026-09-07T17:00"),crew,id});}});
        Database reopened(f.db.path());reopened.session([&](DatabaseSession &s){QSet<QString> columns;for(auto row:s.rows("PRAGMA table_info(tasks)"))columns.insert(row["name"].toString());for(const auto &name:QStringList{"calculated_start","calculated_finish","calculated_crew_id","schedule_reason"})QVERIFY(!columns.contains(name));});auto runs=reopened.scheduleRuns();if(scenario==3){QVERIFY(runs.isEmpty());return;}QCOMPARE(runs.size(),scenario>=4?2:1);QCOMPARE(runs[0]["name"].toString(),scenario==4?QStringLiteral("迁移前旧版结果"):QStringLiteral("迁移前当前计划"));int imported=runs[0]["id"].toInt();auto importedResult=reopened.scheduleResults(imported)[id];QCOMPARE(importedResult.reason,QStringLiteral("旧版结果"));if(scenario==0 || scenario>=4){QVERIFY(importedResult.dates);QCOMPARE(importedResult.dates->start,civil(QDate(2026,9,7),QTime(8,0)));QCOMPARE(importedResult.crewId.value(),crew);}else QVERIFY(!importedResult.dates);if(current){QCOMPARE(reopened.currentScheduleRunId(),current);QCOMPARE(reopened.scheduleResults()[id].reason,QStringLiteral("已有版本"));}else QCOMPARE(reopened.currentScheduleRunId().value(),imported);Database again(f.db.path());QCOMPARE(again.scheduleRuns().size(),runs.size());
    }
    void failedLegacyImportRollsBackSchemaAndHistory() {
        Fixture f;int id=task(f.db,"不完整旧库");f.db.session([&](DatabaseSession &s){s.execute("ALTER TABLE tasks ADD COLUMN calculated_crew_id INTEGER");s.execute("ALTER TABLE tasks ADD COLUMN schedule_reason TEXT NOT NULL DEFAULT ''");s.execute("UPDATE tasks SET calculated_crew_id=999999,schedule_reason='旧班组已缺失' WHERE id=?",{id});});QVERIFY_THROWS_EXCEPTION(std::runtime_error, Database(f.db.path()));
        f.db.session([&](DatabaseSession &s){QVERIFY(s.rows("SELECT * FROM schedule_runs").isEmpty());auto row=s.rows("SELECT calculated_crew_id,schedule_reason FROM tasks WHERE id=?",{id}).first();QCOMPARE(row["calculated_crew_id"].toInt(),999999);QCOMPARE(row["schedule_reason"].toString(),QStringLiteral("旧班组已缺失"));});
    }
    void processScopeAndManualPriority() {
        Fixture f;int a=f.db.addProcessTemplate({0,"基层处理"}),b=f.db.addProcessTemplate({0,"自流平"});int rule=f.db.addProcessTemplateDependency({a,b,1,LagCalendar::CalendarDay,"process"});QVector<QPair<int,int>> pairs;for(auto name:{"一层A区","二层B区"}){int root=task(f.db,name);Activity child;child.parentId=root;child.name="基层处理实例";child.processTemplateId=a;int first=f.db.addTask(child);child.name="自流平实例";child.processTemplateId=b;int second=f.db.addTask(child);pairs.append({first,second});}QCOMPARE(f.db.syncProcessTemplateDependencies(),2);for(const auto &relation:f.db.dependencies()){QVERIFY(pairs.contains({relation.predecessor,relation.successor}));QCOMPARE(relation.sourceType,QStringLiteral("process_template"));QCOMPARE(relation.templateRelationId.value(),rule);QCOMPARE(relation.lagDays,1.0);}QVector<int> ids;for(auto relation:f.db.dependencies())ids.append(relation.id);f.db.deleteDependencies(ids);int manual=f.db.addDependency({pairs[0].first,pairs[0].second});QCOMPARE(f.db.syncProcessTemplateDependencies(),1);QCOMPARE(getDependency(f.db,manual).sourceType,QStringLiteral("manual"));QCOMPARE(f.db.dependencies().size(),2);int third=f.db.addProcessTemplate({0,"工艺C"});f.db.addProcessTemplateDependency({b,third});QVERIFY_THROWS_EXCEPTION(std::invalid_argument, f.db.addProcessTemplateDependency({third,a}));
    }
    void completeWorkTemplateChainAndRuleRebuild() {
        Fixture f;int library=f.db.addProcessTemplate({0,"自流平作业","泥瓦工"});QVector<int> steps;QStringList names{"施工图批准","材料运至作业面","自流平施工","养护","验收通过"};QVector<ActivityType> types{ActivityType::Milestone,ActivityType::Logistics,ActivityType::Construction,ActivityType::Waiting,ActivityType::Milestone};QVector<StepRole> roles{StepRole::Prerequisite,StepRole::Prerequisite,StepRole::Execution,StepRole::Postcondition,StepRole::Output};QVector<int> minutes{0,60,480,1440,0};for(int i=0;i<5;++i){WorkTemplateStep step;step.templateId=library;step.name=names[i];step.type=types[i];step.role=roles[i];step.durationMinutes=minutes[i];step.defaultTrade="泥瓦工";step.eventStatus=i==0?EventStatus::Pending:EventStatus::Derived;if(i==3)step.calendar=CalendarType::Elapsed;steps.append(f.db.addWorkTemplateStep(step));}QSet<int> rules;for(int i=0;i<4;++i)rules.insert(f.db.addWorkTemplateStepDependency(library,{steps[i],steps[i+1]}));auto start=civil(QDate(2026,9,7),QTime(8,0));int root=f.db.createWorkTemplateInstance(library,"3层A区自流平",std::nullopt,start);auto children=f.db.directChildren(root);QCOMPARE(children.size(),5);for(int i=0;i<5;++i){QCOMPARE(children[i].name,names[i]);QCOMPARE(children[i].templateInstanceId.value(),root);QCOMPARE(children[i].earliestStart,start);QCOMPARE(children[i].durationMinutes,minutes[i]);}QCOMPARE(children[0].eventStatus,EventStatus::Pending);QCOMPARE(children[3].calendar,CalendarType::Elapsed);QCOMPARE(f.db.dependencies().size(),4);QSet<int> sources;for(auto relation:f.db.dependencies()){QCOMPARE(relation.sourceType,QStringLiteral("work_template"));sources.insert(relation.workTemplateStepRelationId.value());}QCOMPARE(sources,rules);for(int rule:rules)f.db.deleteWorkTemplateStepDependency(rule);f.db.syncWorkTemplateDependencies();QVERIFY(f.db.dependencies().isEmpty());QCOMPARE(f.db.directChildren(root).size(),5);
    }
};
QTEST_GUILESS_MAIN(DatabaseContractTests)
#include "database_contract_tests.moc"
