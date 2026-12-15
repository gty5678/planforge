#include "workface_fixtures.h"
#include <QtTest>
#include <QTemporaryDir>
#include "planforge/application.h"
using namespace pf;
class ProjectTests:public QObject {
    Q_OBJECT
private slots:
    void cancellationAndBadDemandPreservePublishedRun(){
        QTemporaryDir dir;Database db(dir.filePath("cancel.db"));
        Resource resource;resource.type=ResourceType::Equipment;resource.name="吊车";
        int rid=db.addResource(resource);
        Activity task;task.name="运输";task.type=ActivityType::Waiting;
        int id=db.addTask(task,{rid});SchedulingService service(db);
        auto first=service.recalculate();QVERIFY(first.runId>0);
        std::atomic_bool cancel=true;
        auto cancelled=service.recalculate(std::nullopt,&cancel);
        QCOMPARE(cancelled.result.status,ScheduleStatus::Cancelled);
        QCOMPARE(cancelled.runId,0);
        auto demand=db.task(id)->resources.first();demand.demand=2;
        db.saveOccupancy(id,OccupancyMode::ProductiveTime,{demand});
        auto rejected=service.recalculate();
        QCOMPARE(rejected.result.status,ScheduleStatus::Infeasible);QCOMPARE(rejected.runId,0);
        QCOMPARE(db.currentScheduleRunId().value(),first.runId);
        QCOMPARE(db.scheduleRuns().size(),1);
    }
    void inventoryRoundTripAndAtomicEdit(){
        QTemporaryDir dir;auto path=dir.filePath("stock.db");Database db(path);Activity task;task.name="领料";task.type=ActivityType::Waiting;int id=db.addTask(task);
        auto start=civil(db.projectSettings().projectStart,QTime(8,0));SiteConditions site;site.materials={{1,"钢材","t",start,0}};
        site.stock={{1,StockKind::Demand,25,"t",{},id},{1,StockKind::Expected,25,"t",start.addDays(1),0}};db.saveSiteConditions(site);
        auto result=SchedulingService(db).recalculate();QVERIFY(result.runId>0);QVERIFY(result.result.dates[id].start>=start.addDays(1));
        Database reopened(path);QCOMPARE(reopened.siteConditions().stock.size(),2);QVERIFY(reopened.currentTimeline().contains("预留 -25"));
        site.stock.last().unit="kg";QVERIFY_THROWS_EXCEPTION(std::invalid_argument,reopened.saveSiteConditions(site));
        QCOMPARE(reopened.siteConditions().stock.last().unit,QString("t"));QCOMPARE(reopened.currentScheduleRunId().value(),result.runId);
    }
    void siteTimelineAndLedgerSurviveReopen(){
        QTemporaryDir dir;auto path=dir.filePath("site.db");Database db(path);Resource space;space.type=ResourceType::Workface;space.name="东区";
        int room=db.addResource(space);Activity task;task.type=ActivityType::Waiting;task.name="保护";int id=db.addTask(task,{room});
        SiteConditions site;site.spaceRequirements={{room,SpaceFlag::HandedOver,true,id,{}}};db.saveSiteConditions(site);
        QCOMPARE(SchedulingService(db).recalculate().result.status,ScheduleStatus::Partial);
        site.spaceChanges={{room,SpaceFlag::HandedOver,true,0,civil(db.projectSettings().projectStart,QTime(8,0))}};db.saveSiteConditions(site);
        auto plan=SchedulingService(db).recalculate();QVERIFY(plan.runId>0);Database reopened(path);
        QCOMPARE(reopened.siteConditions().spaceChanges.size(),1);QVERIFY(reopened.currentTimeline().contains("已移交"));
        QCOMPARE(reopened.scheduleResults()[id].occupancy[room].size(),1);
    }
    void diagnosticCannotReplaceCurrentPlan(){
        QTemporaryDir dir;Database db(dir.filePath("site.db"));Activity task;task.name="等待";task.type=ActivityType::Waiting;db.addTask(task);
        auto first=SchedulingService(db).recalculate();auto settings=db.projectSettings();settings.resourceLevelingMode=ResourceLevelingMode::AllowOverload;
        auto analysis=SchedulingService(db).recalculate(settings);QCOMPARE(analysis.runId,0);QCOMPARE(analysis.result.status,ScheduleStatus::Diagnostic);
        QCOMPARE(db.currentScheduleRunId().value(),first.runId);
    }
    void independentCrewSkipsPreviousAssignmentAndKeepsEquipmentConstraints() {
        QTemporaryDir dir;
        Database db(dir.filePath("schedule.db"));
        auto settings=db.projectSettings();
        settings.projectStart=QDate(2026,11,2);
        db.updateSettings(settings);

        Resource crew;
        crew.name="共享班组";
        crew.type=ResourceType::Crew;
        crew.skills={"杂工"};
        const int crewId=db.addResource(crew);
        Resource equipment;
        equipment.name="共享设备";
        equipment.type=ResourceType::Equipment;
        const int equipmentId=db.addResource(equipment);

        Activity task;
        task.name="现场施工";
        task.durationMinutes=60;
        const int independentId=db.addTask(task,{equipmentId});
        task.name="共享班组施工";
        const int sharedId=db.addTask(task);
        task.name="设备作业";
        task.type=ActivityType::Inspection;
        const int equipmentTaskId=db.addTask(task,{equipmentId});

        const auto before=SchedulingService(db).recalculate().result;
        QCOMPARE(before.crewAssignments.value(independentId),crewId);
        QCOMPARE(before.dates.value(sharedId).start,before.dates.value(independentId).finish);

        auto edited=*db.task(independentId);
        edited.independentCrew=true;
        db.updateTask(independentId,edited);
        Database reopened(db.path());
        QVERIFY(reopened.task(independentId)->independentCrew);
        const auto after=SchedulingService(reopened).recalculate().result;
        QVERIFY(!after.crewAssignments.contains(independentId));
        QVERIFY(!reopened.scheduleResults().value(independentId).crewId);
        QCOMPARE(after.crewAssignments.value(sharedId),crewId);
        QCOMPARE(after.dates.value(sharedId).start,after.dates.value(independentId).start);
        QCOMPARE(after.dates.value(equipmentTaskId).start,after.dates.value(independentId).finish);

        edited=*reopened.task(independentId);
        edited.independentCrew=false;
        reopened.updateTask(independentId,edited);
        QCOMPARE(SchedulingService(reopened).recalculate().result.crewAssignments.value(independentId),crewId);
    }
    void independentCrewCarriesOverWhenSplittingByWorkface() {
        QTemporaryDir dir;
        Database db(dir.filePath("schedule.db"));
        Activity task;
        task.name="独立班组施工";
        task.independentCrew=true;
        const int parentId=db.addTask(task);
        const auto children=db.splitTaskByWorkfaces(parentId,workfaceSplits(db,2,60));
        QCOMPARE(children.size(),2);
        const auto result=SchedulingService(db).recalculate().result;
        for (int id:children) {
            QVERIFY(db.task(id)->independentCrew);
            QVERIFY(result.dates.contains(id));
            QVERIFY(!result.crewAssignments.contains(id));
        }
    }
    void editingAndSplittingRouteTasksPreservesCapacityDemand() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Database db(dir.filePath("schedule.db"));
        PathSegment segment;
        segment.name="运输道路";
        segment.capacity=3;
        segment.fromNodeId=db.addPathNode({0,"入口",PathNodeType::Entrance,{}});
        segment.toNodeId=db.addPathNode({0,"出口",PathNodeType::Junction,{}});
        const auto segmentId=db.addPathSegment(segment);
        RouteTemplate route;
        route.name="运输路线";
        const auto routeId=db.addRouteTemplate(route);
        db.addRouteTemplateStep({0,routeId,segmentId,30,2.5});
        const auto instance=db.createRouteInstance(routeId,"运输任务");
        const int taskId=instance.children.first();
        auto task=*db.task(taskId);
        QCOMPARE(task.resources.first().demand,2.5);

        Resource equipment;
        equipment.name="运输设备";
        equipment.type=ResourceType::Equipment;
        const int equipmentId=db.addResource(equipment);
        const int roadId=task.resources.first().id;
        task.notes="仅修改备注";
        db.updateTask(taskId,task,QVector<int>{roadId});
        QCOMPARE(db.task(taskId)->resources.first().demand,2.5);

        db.updateTask(taskId,task,QVector<int>{roadId,equipmentId});
        auto updated=db.task(taskId)->resources;
        QCOMPARE(updated.size(),2);
        QCOMPARE(updated[0].demand,2.5);
        QCOMPARE(updated[1].demand,1.0);
        db.updateTask(taskId,task,QVector<int>{roadId});
        QCOMPARE(db.task(taskId)->resources.size(),1);

        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,db.splitTaskByWorkfaces(taskId,workfaceSplits(db,2,30)));
        QCOMPARE(db.task(taskId)->resources.first().demand,2.5);
    }
    void nestedSummaryUsesLeafWorkAndKeepsItWhenEdited() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Database db(dir.filePath("schedule.db"));
        Activity task;
        task.name="顶层汇总";
        task.durationMinutes=60;
        const int outerId=db.addTask(task);
        task.name="中层汇总";
        task.parentId=outerId;
        const int innerId=db.addTask(task);
        task.name="末级作业";
        task.parentId=innerId;
        task.durationMinutes=180;
        const int workId=db.addTask(task);
        task.name="里程碑";
        task.parentId=outerId;
        task.type=ActivityType::Milestone;
        const int eventId=db.addTask(task);

        QCOMPARE(db.task(innerId)->durationMinutes,180);
        auto summary=*db.task(outerId);
        QCOMPARE(summary.durationMinutes,180);
        db.session([&](DatabaseSession &s){
            QCOMPARE(s.rows("SELECT duration_minutes FROM tasks WHERE id=?",{outerId}).first()["duration_minutes"].toInt(),60);
        });
        summary.notes="修改备注";
        db.updateTask(outerId,summary);
        QCOMPARE(db.task(workId)->durationMinutes,180);
        QCOMPARE(db.task(outerId)->durationMinutes,180);
        QCOMPARE(db.task(eventId)->durationMinutes,0);

        summary.durationMinutes=240;
        db.updateTask(outerId,summary);
        QCOMPARE(db.task(workId)->durationMinutes,240);
        QCOMPARE(db.task(outerId)->durationMinutes,240);
        QCOMPARE(db.task(eventId)->durationMinutes,0);
    }
    void startDateConstraintFollowsChangedWorkSessions() {
        QTemporaryDir directory;Database db(directory.filePath("schedule.db"));auto settings=db.projectSettings();settings.projectStart=QDate(2026,11,2);db.updateSettings(settings);Activity activity;activity.name="有最早日期的验收";activity.type=ActivityType::Inspection;activity.durationMinutes=60;activity.earliestStart=civil(settings.projectStart,QTime(8,0));int id=db.addTask(activity);
        settings.workSessions="06:00-10:00,14:00-18:00";db.updateSettings(settings);auto saved=SchedulingService(db).recalculate();QCOMPARE(saved.result.dates[id].start,civil(settings.projectStart,QTime(6,0)));
        db.session([&](DatabaseSession &s){QCOMPARE(s.rows("SELECT constraint_start FROM tasks WHERE id=?",{id}).first()["constraint_start"].toString(),QStringLiteral("2026-11-02"));});
        // Earlier C++ builds wrote date+time; read it using the original date-only meaning.
        db.session([&](DatabaseSession &s){s.execute("UPDATE tasks SET constraint_start='2026-11-02T08:00' WHERE id=?",{id});});Database reopened(db.path());QCOMPARE(reopened.task(id)->earliestStart,civil(settings.projectStart,QTime(6,0)));
        ProcessTemplate entry;entry.name="日期继承模板";int templateId=db.addProcessTemplate(entry);WorkTemplateStep step;step.templateId=templateId;step.name="验收步骤";step.type=ActivityType::Inspection;db.addWorkTemplateStep(step);int instance=db.createWorkTemplateInstance(templateId,"继承作业",id);
        int from=db.addPathNode({0,"入口"}),to=db.addPathNode({0,"出口"});PathSegment segment;segment.name="通行路段";segment.fromNodeId=from;segment.toNodeId=to;int segmentId=db.addPathSegment(segment);RouteTemplate route;route.name="运输路线";int routeId=db.addRouteTemplate(route);db.addRouteTemplateStep({0,routeId,segmentId,10});auto transport=db.createRouteInstance(routeId,"继承运输",id);
        db.session([&](DatabaseSession &s){auto rows=s.rows("SELECT constraint_start FROM tasks WHERE template_instance_id=? OR route_template_id=?",{instance,routeId});QCOMPARE(rows.size(),4);for(const auto &row:rows)QCOMPARE(row["constraint_start"].toString(),QStringLiteral("2026-11-02"));});QCOMPARE(transport.children.size(),1);
    }
    void exactWorkLedgerSurvivesReopenWithoutFreezingForecast() {
        QTemporaryDir directory;auto path=directory.filePath("schedule.db");Database db(path);auto settings=db.projectSettings();settings.projectStart=QDate(2026,11,2);settings.crewMaxDailyHours=4;settings.crewMaxConsecutiveDays=2;db.updateSettings(settings);Resource crew;crew.name="限工时班组";crew.type=ResourceType::Crew;crew.skills={"杂工"};db.addResource(crew);Activity activity;activity.name="跨休息日施工";activity.durationMinutes=1440;int id=db.addTask(activity);auto first=SchedulingService(db).recalculate();QVERIFY(first.result.productiveIntervals.contains(id));auto ledger=first.result.productiveIntervals[id];QCOMPARE(ledger.size(),6);qint64 seconds=0;for(auto interval:ledger){QVERIFY(interval.start.date()!=QDate(2026,11,4));seconds+=interval.start.secsTo(interval.finish);}QCOMPARE(seconds,qint64(1440*60));Database reopened(path);auto stored=reopened.scheduleResults()[id];QVERIFY(stored.productiveIntervals);QCOMPARE(stored.productiveIntervals->size(),ledger.size());for(int i=0;i<ledger.size();++i){QCOMPARE((*stored.productiveIntervals)[i].start,ledger[i].start);QCOMPARE((*stored.productiveIntervals)[i].finish,ledger[i].finish);}settings.statusDate=QDate(2026,11,11);reopened.updateSettings(settings);reopened.saveCalendarException(QDate(2026,11,5),false,"后来调整的日历");auto replanned=SchedulingService(reopened).recalculate();
        QCOMPARE(replanned.result.dates[id].start.date(),settings.statusDate);
        QCOMPARE(reopened.scheduleResults(first.runId)[id].dates->start,first.result.dates[id].start);
        ActivityExecution facts;facts.status=ExecutionStatus::InProgress;facts.actualStart=first.result.dates[id].start;facts.remainingDurationMinutes=60;
        reopened.saveExecution(id,facts);auto remaining=SchedulingService(reopened).recalculate();
        QCOMPARE(remaining.result.forecast[id].finish.time(),QTime(9,0));QCOMPARE(Database(path).task(id)->execution.actualStart,facts.actualStart);
        reopened.session([&](DatabaseSession &s){QSet<QString> columns;for(auto row:s.rows("PRAGMA table_info(tasks)"))columns.insert(row["name"].toString());QVERIFY(!columns.contains("productive_intervals"));});
    }
    void summaryContainingOnlyEventsKeepsItsZeroAggregate() {
        QTemporaryDir dir;Database db(dir.filePath("schedule.db"));auto settings=db.projectSettings();settings.projectStart=QDate(2026,11,2);db.updateSettings(settings);Activity root;root.name="验收事件汇总";int parent=db.addTask(root);Activity event;event.name="开工许可";event.parentId=parent;event.type=ActivityType::Milestone;event.durationMinutes=0;event.eventStatus=EventStatus::Pending;int id=db.addTask(event);QCOMPARE(db.task(parent)->durationMinutes,0);auto pending=SchedulingService(db).recalculate();QVERIFY(!pending.result.dates.contains(parent));QCOMPARE(pending.result.pendingTaskIds,QSet<int>{id});
        event.eventStatus=EventStatus::Occurred;event.eventTime=civil(QDate(2026,11,2),QTime(9,0));db.updateTask(id,event);auto saved=SchedulingService(db).recalculate();QVERIFY(saved.result.isComplete());QCOMPARE(saved.result.dates[parent].start,event.eventTime);QCOMPARE(saved.result.dates[parent].finish,event.eventTime);db.session([&](DatabaseSession &s){QCOMPARE(s.rows("SELECT duration_minutes FROM tasks WHERE id=?",{parent}).first()["duration_minutes"].toInt(),480);});
    }
    void settingsCalendarAndTrades() {
        QTemporaryDir dir;QVERIFY(dir.isValid());Database db(dir.filePath("schedule.db"));
        auto p=db.projectSettings();p.planName="计划";p.projectStart=QDate(2026,9,7);p.weekendWorking=true;
        p.workSessions="13:00-17:00，08:00-12:00";p.overtimeLunch=true;p.overtimeNight=true;p.overtimeHoliday=true;
        p.requiredFinish=QDate(2026,12,31);p.statusDate=QDate(2026,9,8);p.optimizationGoal=OptimizationGoal::Continuity;
        p.crewMaxDailyHours=10;p.crewMaxConsecutiveDays=5;p.resourceLevelingMode=ResourceLevelingMode::AllowOverload;p.autoRecalculate=false;
        db.updateSettings(p);db.saveCalendarException(QDate(2026,9,9),false,"节日");
        auto loaded=db.projectSettings();QCOMPARE(loaded.planName,p.planName);QCOMPARE(loaded.optimizationGoal,p.optimizationGoal);QCOMPARE(loaded.resourceLevelingMode,p.resourceLevelingMode);QCOMPARE(loaded.requiredFinish,p.requiredFinish);QVERIFY(!loaded.autoRecalculate);
        auto calendar=loaded.calendar(db.calendarExceptionMap());QCOMPARE(calendar.sessions.size(),2);QCOMPARE(calendar.sessions.first(),qMakePair(QTime(8,0),QTime(17,0)));QCOMPARE(calendar.sessions.last().second,QTime(22,0));QVERIFY(calendar.isWorkingDay(QDate(2026,9,9)));
        loaded.overtimeHoliday=false;QVERIFY(!loaded.calendar(db.calendarExceptionMap()).isWorkingDay(QDate(2026,9,9)));
        db.deleteCalendarException(QDate(2026,9,9));QVERIFY(db.calendarExceptionMap().isEmpty());
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, WorkCalendar::parseSessions("bad"));
        loaded.workSessions="08:00-13:00,12:00-17:00";loaded.overtimeLunch=false;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, loaded.calendar());
        db.addTrade("抹灰工","#aabbcc");Resource crew;crew.name="抹灰班";crew.type=ResourceType::Crew;crew.skills={"抹灰工"};db.addResource(crew);
        Activity task;task.name="抹灰";task.trade="抹灰工";db.addTask(task);
        int templateId=db.addProcessTemplate({0,"抹灰模板","抹灰工",{}});
        WorkTemplateStep step;step.templateId=templateId;step.name="抹灰步骤";step.defaultTrade="抹灰工";db.addWorkTemplateStep(step);
        db.updateTrade("抹灰工","粉刷工","#112233");QCOMPARE(db.tasks().first().trade,QStringLiteral("粉刷工"));QCOMPARE(db.resources(ResourceType::Crew).first().skills,QStringList{"粉刷工"});QCOMPARE(db.workTemplateSteps(templateId).first().defaultTrade,QStringLiteral("粉刷工"));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.deleteTrade("粉刷工"));QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.deleteTrade("杂工"));QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.updateTrade("杂工","其他","#112233"));
        db.addTrade("临时工","#abcdef");db.deleteTrade("临时工");
    }
    void workflowRulesAndDeletion() {
        QTemporaryDir dir;QVERIFY(dir.isValid());Database db(dir.filePath("schedule.db"));
        int templateId=db.addProcessTemplate({0,"地坪作业","泥瓦工",{}});
        WorkTemplateStep step;step.templateId=templateId;step.name="材料到场";step.type=ActivityType::Milestone;step.role=StepRole::Prerequisite;step.eventStatus=EventStatus::Pending;int eventStep=db.addWorkTemplateStep(step);
        step.name="施工";step.type=ActivityType::Construction;step.role=StepRole::Execution;step.defaultTrade="泥瓦工";step.durationMinutes=480;int workStep=db.addWorkTemplateStep(step);
        Dependency rule{eventStep,workStep,1,LagCalendar::CalendarDay};int ruleId=db.addWorkTemplateStepDependency(templateId,rule);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.addWorkTemplateStepDependency(templateId,{workStep,eventStep}));
        int root=db.createWorkTemplateInstance(templateId,"一层地坪");auto tasks=db.tasks();QCOMPARE(tasks.size(),3);QCOMPARE(db.dependencies().size(),1);QCOMPARE(db.dependencies().first().sourceType,QStringLiteral("work_template"));
        auto event=std::find_if(tasks.begin(),tasks.end(),[&](const auto &t){return t.workTemplateStepId==eventStep;});
        auto work=std::find_if(tasks.begin(),tasks.end(),[&](const auto &t){return t.workTemplateStepId==workStep;});QVERIFY(event!=tasks.end());QVERIFY(work!=tasks.end());QCOMPARE(event->eventStatus,EventStatus::Pending);
        int eventId=event->id,workId=work->id;
        db.deleteWorkTemplateStepDependency(ruleId);QVERIFY(db.dependencies().isEmpty());
        db.addWorkTemplateStepDependency(templateId,{eventStep,workStep,2,LagCalendar::Workday});db.syncWorkTemplateDependencies();QCOMPARE(db.dependencies().first().lagDays,2.0);
        db.deleteDependencies({db.dependencies().first().id});db.addDependency({eventId,workId});QCOMPARE(db.syncWorkTemplateDependencies(),0);QCOMPARE(db.dependencies().first().sourceType,QStringLiteral("manual"));
        int other=db.addProcessTemplate({0,"验收作业","安装工",{}});WorkTemplateStep inspection;inspection.templateId=other;inspection.name="验收";inspection.type=ActivityType::Inspection;int inspectionStep=db.addWorkTemplateStep(inspection);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.addWorkTemplateStepDependency(templateId,{workStep,inspectionStep}));
        int otherRoot=db.createWorkTemplateInstance(other,"一层验收");db.addProcessTemplateDependency({templateId,other,3});
        QCOMPARE(db.syncProcessTemplateDependencies(),1);auto relations=db.dependencies();QCOMPARE(relations.size(),2);
        auto generated=std::find_if(relations.begin(),relations.end(),[](const auto &d){return d.sourceType=="process_template";});QVERIFY(generated!=relations.end());QCOMPARE(generated->predecessor,workId);
        auto current=db.tasks();auto final=std::find_if(current.begin(),current.end(),[&](const auto &t){return t.parentId==otherRoot;});QCOMPARE(generated->successor,final->id);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.addProcessTemplateDependency({other,templateId}));
        db.deleteProcessTemplate(templateId);QCOMPARE(db.tasks().size(),5);QCOMPARE(db.dependencies().size(),1);QCOMPARE(db.dependencies().first().sourceType,QStringLiteral("manual"));
        current=db.tasks();auto preserved=std::find_if(current.begin(),current.end(),[&](const auto &t){return t.id==root;});QVERIFY(preserved!=current.end());QVERIFY(!preserved->processTemplateId);
    }
    void processRulesPairSegmentsWithinScope() {
        QTemporaryDir dir;QVERIFY(dir.isValid());Database db(dir.filePath("schedule.db"));
        int a=db.addProcessTemplate({0,"A","杂工",{}}),b=db.addProcessTemplate({0,"B","杂工",{}});
        db.addProcessTemplateDependency({a,b,2,LagCalendar::Workday,"handover"});
        Activity task;task.name="区域";int scope=db.addTask(task);
        task.name="A";task.parentId=scope;task.processTemplateId=a;int first=db.addTask(task);
        task.name="B";task.processTemplateId=b;int second=db.addTask(task);
        auto splits=workfaceSplits(db,2,240);auto left=db.splitTaskByWorkfaces(first,splits);std::reverse(splits.begin(),splits.end());auto right=db.splitTaskByWorkfaces(second,splits);std::reverse(right.begin(),right.end());
        QCOMPARE(db.syncProcessTemplateDependencies(),2);auto relations=db.dependencies();
        for(int i=0;i<2;++i){QCOMPARE(relations[i].predecessor,left[i]);QCOMPARE(relations[i].successor,right[i]);QCOMPARE(relations[i].calendar,LagCalendar::Workday);}
        QCOMPARE(db.syncProcessTemplateDependencies(),2);QCOMPARE(db.dependencies().size(),2);
    }
    void operationRulesConnectOnlyMatchingWorkfaces() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Database db(dir.filePath("schedule.db"));
        const int preparation=db.addProcessTemplate({0,"基层处理"});
        const int leveling=db.addProcessTemplate({0,"自流平"});
        const int rule=db.addProcessTemplateDependency(
            {preparation,leveling,2,LagCalendar::CalendarDay,"handover"});
        const auto faces=workfaceSplits(db,3,480);
        const auto add=[&](int operation,int face) {
            Activity task;
            task.name=operation==preparation?"基层处理":"自流平";
            task.processTemplateId=operation;
            return db.addTask(task,{faces[face].workfaceId});
        };

        const int eastBefore=add(preparation,0);
        const int westBefore=add(preparation,1);
        add(preparation,2);
        const int westAfter=add(leveling,1);
        const int eastAfter=add(leveling,0);

        QCOMPARE(db.syncProcessTemplateDependencies(),2);
        const auto relations=db.dependencies();
        QCOMPARE(relations.size(),2);
        QMap<int,int> actual;
        for(const auto &relation:relations) {
            actual.insert(relation.predecessor,relation.successor);
            QCOMPARE(relation.templateRelationId,std::optional<int>(rule));
            QCOMPARE(relation.lagDays,2.0);
            QCOMPARE(relation.category,QStringLiteral("handover"));
        }
        const QMap<int,int> expected{{eastBefore,eastAfter},{westBefore,westAfter}};
        QCOMPARE(actual,expected);
    }
    void servicePublishesOnlySuccessfulCalculation() {
        QTemporaryDir dir;QVERIFY(dir.isValid());Database db(dir.filePath("schedule.db"));
        Activity event;event.name="材料到场";event.type=ActivityType::Milestone;event.durationMinutes=0;event.eventStatus=EventStatus::Pending;int pending=db.addTask(event);
        event.name="开工节点";event.eventStatus=EventStatus::Derived;int first=db.addTask(event);event.name="完成节点";int second=db.addTask(event);
        SchedulingService service(db);auto saved=service.recalculate();QCOMPARE(db.currentScheduleRunId().value(),saved.runId);QVERIFY(saved.result.dates.contains(first));QVERIFY(!saved.result.dates.contains(pending));QCOMPARE(db.scheduleResults()[pending].reason,saved.result.reasons[pending]);
        db.addDependency({first,second});db.addDependency({second,first});
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, service.recalculate());QCOMPARE(db.currentScheduleRunId().value(),saved.runId);QCOMPARE(db.scheduleRuns().size(),1);
    }
    void routeCreatesSequentialLogisticsAndHonorsClosures() {
        QTemporaryDir dir;QVERIFY(dir.isValid());Database db(dir.filePath("schedule.db"));
        auto settings=db.projectSettings();settings.projectStart=QDate(2026,9,7);db.updateSettings(settings);
        Resource crew;crew.name="运输班";crew.type=ResourceType::Crew;crew.skills={"杂工"};db.addResource(crew);
        int loading=db.addPathNode({0,"卸货区",PathNodeType::Loading,{}}),elevator=db.addPathNode({0,"货梯口",PathNodeType::Elevator,{}}),room=db.addPathNode({0,"房间A",PathNodeType::Workface,{}});
        PathSegment segment;segment.name="卸货区至货梯";segment.fromNodeId=loading;segment.toNodeId=elevator;segment.travelMinutes=15;int first=db.addPathSegment(segment);
        segment.name="货梯至房间A";segment.fromNodeId=elevator;segment.toNodeId=room;segment.travelMinutes=10;int second=db.addPathSegment(segment);
        int route=db.addRouteTemplate({0,"卸货区至房间A","杂工",{},std::nullopt});
        db.addRouteTemplateStep({0,route,first});db.addRouteTemplateStep({0,route,second});
        auto instance=db.createRouteInstance(route,"瓷砖运输");QCOMPARE(instance.children.size(),2);
        auto relations=db.dependencies();QCOMPARE(relations.size(),1);QCOMPARE(relations.first().predecessor,instance.children[0]);QCOMPARE(relations.first().successor,instance.children[1]);QCOMPARE(relations.first().category,QStringLiteral("logistics"));
        auto saved=SchedulingService(db).recalculate();QCOMPARE(saved.result.dates[instance.children[0]].start,civil(QDate(2026,9,7),QTime(8,0)));QCOMPARE(saved.result.dates[instance.children[1]].finish,civil(QDate(2026,9,7),QTime(8,25)));
        db.savePathSegmentCalendarException(first,QDate(2026,9,7),false,"封路");QCOMPARE(db.pathSegmentCalendarExceptions(first).first().name,QStringLiteral("封路"));
        auto pool=db.resources();auto resource=std::find_if(pool.begin(),pool.end(),[&](const auto &r){return r.pathSegmentId==first;});QVERIFY(resource!=pool.end());QVERIFY(!resource->availabilityExceptions[QDate(2026,9,7)]);
        saved=SchedulingService(db).recalculate();QCOMPARE(saved.result.dates[instance.children[0]].start.date(),QDate(2026,9,8));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.deletePathNode(loading));QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.deletePathSegment(first));
        db.deleteTask(instance.summaryId);db.deleteRouteTemplate(route);db.deletePathSegment(first);db.deletePathSegment(second);db.deletePathNode(loading);QCOMPARE(db.pathNodes().size(),2);QVERIFY(db.resources(ResourceType::Access).isEmpty());
    }
    void routeAlternativesAndDynamicGates() {
        QTemporaryDir dir;QVERIFY(dir.isValid());Database db(dir.filePath("schedule.db"));
        auto settings=db.projectSettings();settings.projectStart=QDate(2026,9,7);db.updateSettings(settings);
        int a=db.addPathNode({0,"A"}),b=db.addPathNode({0,"B"});
        Activity event;event.name="开放";event.type=ActivityType::Milestone;event.durationMinutes=0;event.eventStatus=EventStatus::Pending;int opened=db.addTask(event);
        PathSegment segment;segment.name="主通道";segment.fromNodeId=a;segment.toNodeId=b;segment.activationEventId=opened;segment.isWorkface=true;int primarySegment=db.addPathSegment(segment);
        segment.name="备用通道";segment.activationEventId.reset();segment.isWorkface=false;int alternativeSegment=db.addPathSegment(segment);
        int alternative=db.addRouteTemplate({0,"备用路线"});db.addRouteTemplateStep({0,alternative,alternativeSegment});
        int primary=db.addRouteTemplate({0,"首选路线","杂工",{},alternative});db.addRouteTemplateStep({0,primary,primarySegment});
        auto instance=db.createRouteInstance(primary,"材料运输");auto tasks=db.tasks();auto child=std::find_if(tasks.begin(),tasks.end(),[&](const auto &t){return t.id==instance.children.first();});QCOMPARE(child->routeTemplateId.value(),alternative);QCOMPARE(child->resources.first().pathSegmentId.value(),alternativeSegment);
        RouteTemplate reverse{alternative,"备用路线","杂工",{},primary};QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.updateRouteTemplate(alternative,reverse));
        event.eventStatus=EventStatus::Occurred;event.eventTime=civil(QDate(2026,9,7),QTime(8,0));db.updateTask(opened,event);
        auto available=db.createRouteInstance(primary,"开放后运输");tasks=db.tasks();child=std::find_if(tasks.begin(),tasks.end(),[&](const auto &t){return t.id==available.children.first();});QCOMPARE(child->routeTemplateId.value(),primary);QVERIFY(child->resources.first().isWorkface);QCOMPARE(child->resources.first().activationEventId.value(),opened);
        db.deleteTask(opened);auto segments=db.pathSegments();auto p=std::find_if(segments.begin(),segments.end(),[&](const auto &s){return s.id==primarySegment;});QVERIFY(!p->activationEventId);
    }
    void routeDirectionConnectivityAndRollback() {
        QTemporaryDir dir;QVERIFY(dir.isValid());Database db(dir.filePath("schedule.db"));
        int a=db.addPathNode({0,"A"}),b=db.addPathNode({0,"B"}),c=db.addPathNode({0,"C"});
        PathSegment segment;segment.name="A-B";segment.fromNodeId=a;segment.toNodeId=b;segment.direction=PathDirection::Forward;int first=db.addPathSegment(segment);
        segment.name="B-C";segment.fromNodeId=b;segment.toNodeId=c;segment.direction=PathDirection::TwoWay;int second=db.addPathSegment(segment);
        int route=db.addRouteTemplate({0,"测试路线"});QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.addRouteTemplateStep({0,route,first,10,1,true}));QVERIFY(db.routeTemplateSteps(route).isEmpty());
        db.addRouteTemplateStep({0,route,first});QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.addRouteTemplateStep({0,route,second,10,1,true}));
        db.addRouteTemplateStep({0,route,second});QCOMPARE(db.routeTemplateSteps(route).size(),2);
        auto count=db.resources().size();segment.name="错误路段";segment.fromNodeId=a;segment.toNodeId=999;QVERIFY_THROWS_EXCEPTION(std::runtime_error, db.addPathSegment(segment));QCOMPARE(db.resources().size(),count);
        Activity task;task.name="活动";int notEvent=db.addTask(task);segment.toNodeId=c;segment.activationEventId=notEvent;QVERIFY_THROWS_EXCEPTION(std::invalid_argument, db.addPathSegment(segment));
    }
    void constraintOverviewCombinesStateCapabilityAndSpace() {
        QTemporaryDir dir;QVERIFY(dir.isValid());Database db(dir.filePath("schedule.db"));
        Activity event;event.name="场地开放";event.type=ActivityType::Milestone;event.durationMinutes=0;event.eventStatus=EventStatus::Pending;int gate=db.addTask(event);
        int a=db.addPathNode({0,"入口"}),b=db.addPathNode({0,"场地"});PathSegment path;path.name="施工便道";path.fromNodeId=a;path.toNodeId=b;path.capacity=4;path.isWorkface=true;path.activationEventId=gate;int segment=db.addPathSegment(path);
        auto resource=db.resources(ResourceType::Access).first();Resource crew;crew.name="泥瓦班";crew.type=ResourceType::Crew;crew.skills={"泥瓦工"};int crewId=db.addResource(crew);db.saveCrewCalendarExceptions(crewId,{QDate(2026,9,8)},false,"现场休息");
        Activity work;work.name="便道施工";work.trade="泥瓦工";work.noisy=true;work.spatialOccupancy=SpatialOccupancy::Close;work.earliestStart=civil(QDate(2026,9,7),QTime(8,0));int task=db.addTask(work,{resource.id});db.addDependency({gate,task});
        auto rows=db.constraintOverview();QSet<QString> categories;bool closed=false,pending=false,calendar=false;
        for(const auto &row:rows){categories.insert(row.category);closed|=row.rule.contains("完全封闭") && row.rule.contains("需求 4");pending|=row.status.contains("阻断后续");calendar|=row.status=="现场休息";}
        QVERIFY(categories.contains("noise"));QVERIFY(categories.contains("event"));QVERIFY(categories.contains("crew"));QVERIFY(categories.contains("access"));QVERIFY(categories.contains("dynamic_path"));QVERIFY(categories.contains("crew_calendar"));QVERIFY(closed);QVERIFY(pending);QVERIFY(calendar);
        db.deleteTask(task);db.deletePathSegment(segment);
    }
};
QTEST_GUILESS_MAIN(ProjectTests)
#include "project_tests.moc"
