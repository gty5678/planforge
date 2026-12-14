#include <QtTest>
#include "planforge/scheduler.h"
#include "planforge/resource_allocation.h"
using namespace pf;
class CoreTests : public QObject {
    Q_OBJECT
private slots:
    void phasesAndExplicitReleaseUseHalfOpenSpans(){
        auto start=civil(QDate(2026,11,2),QTime(8,0));Resource pump;pump.id=5;pump.type=ResourceType::Equipment;
        Activity work;work.id=1;work.resources={pump};Activity next=work;next.id=2;next.durationMinutes=30;
        Activity gate;gate.id=3;gate.type=ActivityType::Milestone;gate.durationMinutes=0;gate.eventStatus=EventStatus::Planned;gate.eventTime=start.addDays(1);
        auto run=[&]{return SchedulingEngine::calculate({work,next,gate},{},start);};auto &demand=work.resources.first();
        demand.occupancy=OccupancyMode::StartPhase;demand.phaseMinutes=60;QCOMPARE(run().dates[2].start,start.addSecs(3600));
        demand.occupancy=OccupancyMode::FinishPhase;QCOMPARE(run().occupancy[1][5].first().start.time(),QTime(16,0));QCOMPARE(run().dates[2].start,start);
        demand.occupancy=OccupancyMode::UntilReleaseEvent;demand.releaseEventId=3;
        auto result=run();QCOMPARE(result.status,ScheduleStatus::Feasible);QCOMPARE(result.dates[2].start,gate.eventTime);
        gate.eventStatus=EventStatus::Pending;QVERIFY(run().pendingTaskIds.contains(2));
        demand.releaseEventId=1;QVERIFY(run().reasons[1].contains("自锁"));
    }
    void historicalCapacityIsReportedWithoutMovingWork(){
        auto start=civil(QDate(2026,11,2),QTime(8,0));Resource pump;pump.id=4;pump.name="泵";pump.type=ResourceType::Equipment;
        Activity first;first.id=1;first.resources={pump};auto &facts=first.execution;facts.status=ExecutionStatus::Completed;
        facts.actualStart=start;facts.actualFinish=start.addSecs(600);facts.actualOccupancy[4]={{start,facts.actualFinish}};
        Activity second=first;second.id=2;auto result=SchedulingEngine::calculate({first,second},{},start);
        QVERIFY(result.historicalConflicts.contains(0));QCOMPARE(result.dates[2].start,start);QVERIFY(result.violations.isEmpty());
    }
    void derivedClosingAndPausedHold(){
        auto start=civil(QDate(2026,11,2),QTime(8,0));Resource room;room.id=4;room.type=ResourceType::Workface;room.deactivationEventId=2;
        Activity task;task.id=1;task.resources={room};Activity gate;gate.id=2;gate.type=ActivityType::Milestone;gate.durationMinutes=0;
        QVERIFY(SchedulingEngine::calculate({task,gate},{},start).pendingTaskIds.contains(1));
        task.resources[0].deactivationEventId.reset();Activity held=task;held.id=3;held.execution.status=ExecutionStatus::Suspended;held.execution.actualStart=start;
        ScheduleOptions options;options.statusDate=start.date().addDays(1);
        auto run=[&]{return SchedulingEngine::calculate({task,held},{},start,{},std::nullopt,options);};
        QVERIFY(run().pendingTaskIds.contains(1));held.resources[0].occupancy=OccupancyMode::ProductiveTime;
        QCOMPARE(run().dates[1].start,start.addDays(1));
        ScheduleModel model{{task},{},start};model.site.spaceChanges={{4,SpaceFlag::Protected,true,0,start}};
        QVERIFY(SchedulingEngine::calculate(model).pendingTaskIds.contains(1));
    }
    void inventoryCannotBorrowFutureReservations(){
        auto start=civil(QDate(2026,11,2),QTime(8,0));Activity first,second;first.id=1;second.id=2;first.earliestStart=start.addDays(1);
        ScheduleModel model{{first,second},{},start};auto &site=model.site;site.materials={{1,"钢材","t",start,40}};
        site.stock={{1,StockKind::Demand,25,"t",{},1},{1,StockKind::Demand,25,"t",{},2},{1,StockKind::Pending,20,"t",{},0}};
        auto run=[&]{return SchedulingEngine::calculate(model);};auto partial=run();QVERIFY(partial.pendingTaskIds.contains(2));QVERIFY(partial.reasons[2].contains("10"));
        site.stock.last()={1,StockKind::Expected,20,"t",start.addDays(2),0};auto scheduled=run();
        QCOMPARE(scheduled.status,ScheduleStatus::Feasible);QCOMPARE(scheduled.dates[2].start,start.addDays(2));
        QCOMPARE(scheduled.reservations[2][1],25.0);QCOMPARE(run().reservations,scheduled.reservations);
        site.stock.last().quantity=5;QVERIFY(run().pendingTaskIds.contains(2));
        site.stock.last().unit="kg";QVERIFY_THROWS_EXCEPTION(std::invalid_argument,run());
    }
    void inventoryFactsSurviveCancellation(){
        auto start=civil(QDate(2026,11,2),QTime(8,0));Activity task;task.id=1;task.execution.status=ExecutionStatus::InProgress;
        task.execution.actualStart=start;task.execution.remainingDurationMinutes=90;ScheduleOptions options;options.statusDate=start.date().addDays(1);
        ScheduleModel model{{task},{},start};auto &site=model.site;site.materials={{1,"钢材","t",start,15}};
        site.stock={{1,StockKind::Demand,25,"t",{},1},{1,StockKind::Consumed,10,"t",start,1}};
        auto run=[&]{return SchedulingEngine::calculate(model,options);};QCOMPARE(run().reservations[1][1],15.0);
        site.stock.last().time=start.addSecs(600);QVERIFY(run().pendingTaskIds.contains(1));
        site.stock.append({1,StockKind::Received,10,"t",start.addSecs(600),0});QCOMPARE(run().reservations[1][1],15.0);
        model.tasks[0].execution.status=ExecutionStatus::Cancelled;model.tasks[0].execution.remainingDurationMinutes.reset();
        auto cancelled=run();QVERIFY(cancelled.reservations.isEmpty());QVERIFY(cancelled.siteTimeline.last().contains("实际余额 15"));
        site.materials[0].openingStock=-1;QVERIFY(run().historicalConflicts.contains(0));
    }
    void spaceRequiresPositiveEvidenceAndRespectsRelease(){
        auto start=civil(QDate(2026,11,2),QTime(8,0));Resource room;room.id=10;room.type=ResourceType::Workface;
        Activity task;task.id=1;task.resources={room};Activity release;release.id=2;release.durationMinutes=60;
        ScheduleModel model{{task,release},{},start};auto &site=model.site;
        site.spaceRequirements={{10,SpaceFlag::Accepted,true,1,{}},{10,SpaceFlag::Closed,false,1,{}}};
        auto run=[&]{return SchedulingEngine::calculate(model);};QVERIFY(run().pendingTaskIds.contains(1));
        site.spaceChanges={{10,SpaceFlag::Accepted,true,0,start},{10,SpaceFlag::Closed,true,0,start},{10,SpaceFlag::Closed,false,2,{}}};
        auto result=run();QCOMPARE(result.status,ScheduleStatus::Feasible);QCOMPARE(result.dates[1].start,start.addSecs(3600));
        site.spaceChanges.last().taskId=1;QVERIFY(run().reasons[1].contains("自锁"));
        site.spaceChanges.last()={10,SpaceFlag::Closed,false,0,start.addSecs(600)};QCOMPARE(run().dates[1].start,start.addSecs(600));
    }
    void productionUsesRemainingSingleCrewHours(){
        Activity task;task.id=1;task.crewRequired=true;task.production={DurationMode::QuantityDriven,600,"m²",3.75,0.8};
        Resource crew;crew.id=10;crew.type=ResourceType::Crew;crew.skills={task.trade};
        QCOMPARE(forecastMinutes(task).value(),12000);auto start=civil(QDate(2026,11,2),QTime(8,0));
        task.execution.status=ExecutionStatus::InProgress;task.execution.actualStart=start;task.execution.completedQuantity=240;
        ScheduleOptions options;options.statusDate=start.date().addDays(1);
        auto result=SchedulingEngine::calculate({task},{},start,{},QVector<Resource>{crew},options);
        QCOMPARE(result.status,ScheduleStatus::Feasible);QCOMPARE(result.crewAssignments[1],10);QCOMPARE(result.forecast[1].finish,WorkCalendar().addMinutes(start.addDays(1),7200));
        task.execution.remainingDurationMinutes=80;QCOMPARE(forecastMinutes(task).value(),80);
        task.production.unitsPerCrewHour=0;QVERIFY_THROWS_EXCEPTION(std::invalid_argument,forecastMinutes(task));
        task.execution={};task.production.mode=DurationMode::Physical;QCOMPARE(finishForTask(task,start,{}).finish.time(),QTime(16,0));
    }
    void occupancyIndependentOfDailyCapacity(){
        auto start=civil(QDate(2026,11,2),QTime(8,0));Resource machine;machine.id=3;machine.type=ResourceType::Equipment;
        Activity work;work.id=1;work.resources={machine};Activity lunch=work;lunch.id=2;lunch.calendar=CalendarType::Elapsed;lunch.durationMinutes=60;
        Activity gate;gate.id=3;gate.type=ActivityType::Milestone;gate.durationMinutes=0;gate.eventStatus=EventStatus::Occurred;gate.eventTime=start.addSecs(14400);
        auto run=[&]{return SchedulingEngine::calculate({work,lunch,gate},{{3,2}},start);};
        QCOMPARE(run().dates[2].start.time(),QTime(17,0));work.resources[0].occupancy=OccupancyMode::ProductiveTime;
        QCOMPARE(run().dates[2].start,gate.eventTime);work.resources[0].dailyCapacity[start.date()]=1;
        auto result=run();QCOMPARE(result.dates[2].start,gate.eventTime);QCOMPARE(result.occupancy[1][3].size(),2);QCOMPARE(result.status,ScheduleStatus::Feasible);
    }
    void stableAlternativesAndIndependentValidation(){
        auto start=civil(QDate(2026,11,2),QTime(8,0));Activity task;task.id=1;task.crewRequired=true;
        Resource old;old.type=ResourceType::Crew;old.id=3;old.skills={task.trade};old.availableUntil=start.date().addDays(-1);
        Resource other=old;other.id=4;other.availableUntil={};task.previousCrewId=3;task.previousDates=Span{start,start.addDays(1)};
        ScheduleModel model{{task},{},start,{},QVector<Resource>{old,other}};
        auto result=SchedulingEngine::calculate(model);QCOMPARE(result.crewAssignments[1],4);QCOMPARE(result.status,ScheduleStatus::Feasible);
        result.dates[1].finish=start;SchedulingEngine::validate(model,{},result);QCOMPARE(result.status,ScheduleStatus::Invalid);
        Resource required;required.id=12;required.enabled=false;model.tasks[0].resources={required};
        QCOMPARE(SchedulingEngine::calculate(model).status,ScheduleStatus::Partial);
    }
    void occurredIsNotMovedByConflictingProcess(){
        auto start=civil(QDate(2026,11,2),QTime(8,0));Activity work,event;work.id=1;event.id=2;
        event.type=ActivityType::Milestone;event.durationMinutes=0;event.eventStatus=EventStatus::Occurred;event.eventTime=start;
        auto result=SchedulingEngine::calculate({work,event},{{1,2}},start);
        QVERIFY(result.historicalConflicts.contains(2));QCOMPARE(result.dates[2].start,start);
        event.eventStatus=EventStatus::Planned;QVERIFY(SchedulingEngine::calculate({work,event},{{1,2}},start).pendingTaskIds.contains(2));
    }
    void remainingAndActualFinishDriveSuccessors(){
        Activity first,next;first.id=1;next.id=2;auto start=civil(QDate(2026,11,2),QTime(8,0));
        ScheduleModel model{{first,next},{{1,2}},start};ScheduleOptions options;options.statusDate=start.date().addDays(1);
        auto &facts=model.tasks[0].execution;facts.status=ExecutionStatus::InProgress;facts.actualStart=start;
        auto run=[&]{return SchedulingEngine::calculate(model,options);};
        QCOMPARE(run().pendingTaskIds.size(),2);facts.remainingDurationMinutes=60;
        auto result=run();QCOMPARE(result.actuals[1].actualStart,start);QCOMPARE(result.forecast[2].start,start.addDays(1).addSecs(3600));
        facts.status=ExecutionStatus::Suspended;QCOMPARE(run().pendingTaskIds.size(),2);
        facts.resumeAt=start.addDays(2);QCOMPARE(run().forecast[1].start,facts.resumeAt);
        facts={};facts.status=ExecutionStatus::Completed;facts.actualStart=start;facts.actualFinish=start.addSecs(1800);
        result=run();QCOMPARE(result.dates[1].finish,facts.actualFinish);QVERIFY(!result.forecast.contains(1));QCOMPARE(result.dates[2].start,start.addDays(1));
        facts={};facts.status=ExecutionStatus::Cancelled;QVERIFY(run().pendingTaskIds.contains(2));
    }
    void expiredPlanIsNotEvidence() {
        Activity task;task.id=1;
        auto start=civil(QDate(2026,11,2),QTime(8,0));
        task.previousDates=Span{start,start.addDays(1)};
        ScheduleOptions options;options.statusDate=start.date().addDays(3);
        auto result=SchedulingEngine::calculate(ScheduleModel{{task},{},start},options);
        QCOMPARE(result.dates[1].start,start.addDays(3));
        QVERIFY(result.reasons[1].contains("未知"));
    }
    void publicEntryRejectsUnknownStrategyEnums() {
        ScheduleOptions options;options.optimizationGoal=static_cast<OptimizationGoal>(99);QVERIFY_THROWS_EXCEPTION(std::invalid_argument,SchedulingEngine::calculate({}, {},civil(QDate(2026,11,2),QTime(8,0)),WorkCalendar(),std::nullopt,options));options.optimizationGoal=OptimizationGoal::Stable;options.resourceLevelingMode=static_cast<ResourceLevelingMode>(99);QVERIFY_THROWS_EXCEPTION(std::invalid_argument,SchedulingEngine::calculate({}, {},civil(QDate(2026,11,2),QTime(8,0)),WorkCalendar(),std::nullopt,options));
    }
    void recordedCrewHoursKeepFractionalSeconds() {
        Activity task;task.id=1;task.name="精确工作时段";Resource crew;crew.id=1;crew.type=ResourceType::Crew;ScheduleResult schedule;schedule.crewAssignments[1]=crew.id;auto start=civil(QDate(2026,11,2),QTime(8,0,0,250)),finish=start.addMSecs(300500);schedule.dates[1]={start,finish};schedule.productiveIntervals[1]={{start,finish}};auto rows=crewActualWorkIntervals({task},schedule,crew,WorkCalendar());QCOMPARE(rows.size(),1);QCOMPARE(rows.first().hours,300500.0/3600000.0);
    }
    void publicModelAndConvenienceEntryHaveTheSameContract() {
        Activity activity;activity.id=1;auto start=civil(QDate(2026,9,7),QTime(8,0));auto legacy=SchedulingEngine::calculate(QVector<Activity>{activity},{},start);auto typed=SchedulingEngine::calculate(ScheduleModel{{activity},{},start});QVERIFY(typed.isComplete());QCOMPARE(typed.dates[1].start,legacy.dates[1].start);QCOMPARE(typed.dates[1].finish,legacy.dates[1].finish);QCOMPARE(typed.reasons,legacy.reasons);QCOMPARE(typed.crewAssignments,legacy.crewAssignments);QVERIFY(SchedulingEngine::calculate(ScheduleModel{{},{},start}).isComplete());
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, activityType("logistic"));activity.type=static_cast<ActivityType>(999);QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SchedulingEngine::calculate(ScheduleModel{{activity},{},start}));activity.type=ActivityType::Milestone;activity.eventStatus=EventStatus::Pending;activity.durationMinutes=1;QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SchedulingEngine::calculate(ScheduleModel{{activity},{},start}));
    }
    void backfillCannotExtendAnExistingCrewStreak() {
        WorkCalendar calendar;calendar.weekendWorking=true;Resource crew;crew.id=1;crew.name="班组";crew.type=ResourceType::Crew;Allocations allocations;for(int day:{4,5,6})allocations[1].append({civil(QDate(2026,11,day),QTime(8,0)),civil(QDate(2026,11,day),QTime(9,0)),1,day});Activity activity;activity.id=10;activity.durationMinutes=60;ScheduleOptions options;options.crewMaxConsecutiveDays=3;auto slot=earliestResourceSlot(calendar,activity,civil(QDate(2026,11,3),QTime(8,0)),{crew},allocations,options);QCOMPARE(slot.dates.start,civil(QDate(2026,11,4),QTime(9,0)));
    }
    void insertedCrewRestDaysAreNotCountedAsWorkByLaterTasks() {
        WorkCalendar calendar;calendar.weekendWorking=true;Resource crew;crew.id=1;crew.name="班组";crew.type=ResourceType::Crew;ScheduleOptions options;options.crewMaxConsecutiveDays=3;Activity first;first.id=1;first.durationMinutes=1920;auto longTask=earliestResourceSlot(calendar,first,civil(QDate(2026,11,2),QTime(8,0)),{crew},{},options);QCOMPARE(longTask.dates.finish,civil(QDate(2026,11,6),QTime(17,0)));QSet<QDate> worked;for(auto interval:longTask.productiveIntervals)worked.insert(interval.start.date());QVERIFY(!worked.contains(QDate(2026,11,5)));Allocations allocations;allocations[1].append({longTask.dates.start,longTask.dates.finish,1,1,longTask.productiveIntervals});Activity next;next.id=2;next.durationMinutes=60;auto slot=earliestResourceSlot(calendar,next,civil(QDate(2026,11,7),QTime(8,0)),{crew},allocations,options);QCOMPARE(slot.dates.start,civil(QDate(2026,11,7),QTime(8,0)));
    }
    void continuousCrewOccupancyCountsEachDayBeforeLaterWork() {
        WorkCalendar calendar;calendar.weekendWorking=true;Resource crew;crew.id=1;crew.name="班组";crew.type=ResourceType::Crew;Span occupied{civil(QDate(2026,11,2),QTime(8,0)),civil(QDate(2026,11,4),QTime(17,0))};Allocations allocations;allocations[1].append({occupied.start,occupied.finish,1,1,{occupied}});Activity next;next.id=2;next.durationMinutes=60;ScheduleOptions options;options.crewMaxConsecutiveDays=3;auto slot=earliestResourceSlot(calendar,next,civil(QDate(2026,11,5),QTime(8,0)),{crew},allocations,options);QCOMPARE(slot.dates.start,civil(QDate(2026,11,6),QTime(8,0)));
    }
    void dailyCrewCapacityChecksAllDaysOfAnActivity() {
        const QDate monday(2026,11,2);
        const auto start=civil(monday,QTime(8,0));
        Resource crew;
        crew.id=10;
        crew.name="施工班组";
        crew.type=ResourceType::Crew;
        crew.skills={"杂工"};
        crew.dailyCapacity={{monday,2},{monday.addDays(2),2}};
        Activity first;
        first.id=1;
        first.trade="杂工";
        first.crewRequired=true;
        first.durationMinutes=960;
        Activity second=first;
        second.id=2;
        Activity third=first;
        third.id=3;
        third.durationMinutes=480;
        const auto schedule=SchedulingEngine::calculate({first,second,third},{},start,WorkCalendar(),QVector<Resource>{crew});
        QVERIFY(schedule.isComplete());
        QCOMPARE(schedule.dates[1].start,start);
        QCOMPARE(schedule.dates[2].start,civil(monday.addDays(2),QTime(8,0)));
        QCOMPARE(schedule.dates[3].start,start);
        for (int id:{1,2,3}) QCOMPARE(schedule.crewAssignments[id],crew.id);
    }
    void zeroDurationSummaryOfEventsIsAllowed() {
        Activity summary;summary.id=1;summary.durationMinutes=0;Activity event;event.id=2;event.parentId=1;event.type=ActivityType::Milestone;event.durationMinutes=0;event.eventStatus=EventStatus::Occurred;event.eventTime=civil(QDate(2026,11,2),QTime(9,0));auto start=civil(QDate(2026,11,2),QTime(8,0));auto result=SchedulingEngine::calculate({summary,event},{},start);QVERIFY(result.isComplete());QCOMPARE(result.dates[1].start,event.eventTime);QCOMPARE(result.dates[1].finish,event.eventTime);QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SchedulingEngine::calculate({summary},{},start));summary.durationMinutes=-1;QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SchedulingEngine::calculate({summary,event},{},start));
    }
    void calendar() {
        WorkCalendar c;
        auto friday=civil(QDate(2026,11,6),QTime(8,0));
        QCOMPARE(c.addMinutes(friday,480),civil(QDate(2026,11,6),QTime(17,0)));
        QCOMPARE(c.addMinutes(friday,485),civil(QDate(2026,11,9),QTime(8,5)));
        QCOMPARE(c.subtractMinutes(civil(QDate(2026,11,9),QTime(8,5)),485),friday);
        QCOMPARE(c.intervals(friday,c.addMinutes(friday,480)).size(),2);
        c.exceptions[QDate(2026,11,9)]=false;
        QCOMPARE(c.addMinutes(friday,485),civil(QDate(2026,11,10),QTime(8,5)));
        c.sessions={{QTime(7,0),QTime(10,0)}};
        QCOMPARE(c.dailyMinutes(),180);
    }
    void finishToStartWaitsForPredecessor() {
        Activity a; a.id=1; a.durationMinutes=480;
        Activity b; b.id=2; b.durationMinutes=240;
        Activity independent; independent.id=3; independent.durationMinutes=960;
        const auto start=civil(QDate(2026,11,2),QTime(8,0));
        const auto result=SchedulingEngine::calculate({a,b,independent},{{1,2}},start);
        QCOMPARE(result.dates[1].finish,civil(QDate(2026,11,2),QTime(17,0)));
        QCOMPARE(result.dates[2].start,civil(QDate(2026,11,3),QTime(8,0)));
        QCOMPARE(result.dates[3].start,start);
        QVERIFY(result.dates[2].start<result.dates[3].finish);
    }
    void finishToStartRejectsNegativeLag() {
        Activity a; a.id=1; a.durationMinutes=480;
        Activity b; b.id=2; b.durationMinutes=240;
        const QVector<Dependency> dependencies{{1,2,-0.25,LagCalendar::Workday}};
        const auto start=civil(QDate(2026,11,2),QTime(8,0));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SchedulingEngine::calculate({a,b},dependencies,start));
    }
    void finishToStartCycleIsRejected() {
        Activity a; a.id=1; a.durationMinutes=60;
        Activity b; b.id=2; b.durationMinutes=60;
        const QVector<Dependency> dependencies{{1,2},{2,1}};
        const auto start=civil(QDate(2026,11,2),QTime(8,0));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SchedulingEngine::calculate({a,b},dependencies,start));
    }
    void finishToStartResumesAfterCalendarGap() {
        const QDate monday(2026,11,2);
        Activity event;
        event.id=1;
        event.type=ActivityType::Milestone;
        event.eventStatus=EventStatus::Occurred;
        event.durationMinutes=0;
        event.eventTime=civil(monday,QTime(12,30));
        Activity work;
        work.id=2;
        work.durationMinutes=60;
        const auto result=SchedulingEngine::calculate({event,work},{{1,2}},civil(monday,QTime(8,0)));
        QCOMPARE(result.dates[2].start,civil(monday,QTime(13,0)));
    }
    void pathOpeningStillAppliesWithFinishToStart() {
        const QDate monday(2026,11,2);
        Activity gate;
        gate.id=1;
        gate.type=ActivityType::Milestone;
        gate.eventStatus=EventStatus::Occurred;
        gate.durationMinutes=0;
        gate.eventTime=civil(monday,QTime(10,0));
        Resource path;
        path.id=1;
        path.type=ResourceType::Access;
        path.activationEventId=gate.id;
        Activity transport;
        transport.id=2;
        transport.type=ActivityType::Logistics;
        transport.durationMinutes=60;
        transport.resources={path};
        const auto result=SchedulingEngine::calculate({gate,transport},{{1,2}},civil(monday,QTime(8,0)));
        QCOMPARE(result.dates[2].start,gate.eventTime);
    }
    void isolatedDemandOverCapacityIsBlockedOrReported() {
        Resource path;
        path.id=1;
        path.name="运输道路";
        path.type=ResourceType::Access;
        path.capacity=.5;
        Activity transport;
        transport.id=1;
        transport.type=ActivityType::Logistics;
        transport.resources={path};
        const auto start=civil(QDate(2026,11,2),QTime(8,0));
        ScheduleOptions options;
        const auto delayed=SchedulingEngine::calculate({transport},{},start,{},std::nullopt,options);
        QCOMPARE(delayed.pendingTaskIds,QSet<int>{1});
        QVERIFY(delayed.reasons[1].contains(QStringLiteral("资源需求超过容量")));

        options.resourceLevelingMode=ResourceLevelingMode::AllowOverload;
        const auto overloaded=SchedulingEngine::calculate({transport},{},start,{},std::nullopt,options);
        QCOMPARE(overloaded.status,ScheduleStatus::Diagnostic);
        QVERIFY(!overloaded.dates.contains(1));
        transport.resources[0].type=ResourceType::Equipment;
        auto diagnostic=SchedulingEngine::calculate({transport},{},start,{},std::nullopt,options);
        QCOMPARE(diagnostic.status,ScheduleStatus::Diagnostic);QVERIFY(!diagnostic.violations.isEmpty());
    }
    void earliestFinishDoesNotDropScheduledTasks() {
        const QDate monday(2026,11,2);
        const auto at=[monday](int hour){return civil(monday,QTime(hour,0));};
        Activity closing;
        closing.id=1;
        closing.type=ActivityType::Milestone;
        closing.eventStatus=EventStatus::Occurred;
        closing.durationMinutes=0;
        closing.eventTime=at(11);
        Resource path;
        path.id=1;
        path.type=ResourceType::Access;
        path.deactivationEventId=closing.id;
        Resource shared;
        shared.id=2;
        shared.type=ResourceType::Equipment;
        Activity transport;
        transport.id=2;
        transport.type=ActivityType::Logistics;
        transport.durationMinutes=120;
        transport.resources={shared,path};
        transport.previousDates=Span{at(13),at(15)};
        Activity work;
        work.id=3;
        work.priority=1;
        work.durationMinutes=240;
        work.resources={shared};
        work.previousDates=Span{at(8),at(12)};

        ScheduleOptions options;
        const auto stable=SchedulingEngine::calculate({closing,transport,work},{},at(8),{},std::nullopt,options);
        QVERIFY(stable.isComplete());
        options.optimizationGoal=OptimizationGoal::Earliest;
        const auto earliest=SchedulingEngine::calculate({closing,transport,work},{},at(8),{},std::nullopt,options);
        QVERIFY(earliest.isComplete());
        QCOMPARE(earliest.dates[2].finish,at(10));
        QCOMPARE(earliest.dates[3].finish,at(15));
    }
    void pendingAndElapsed() {
        Activity event; event.id=1; event.type=ActivityType::Milestone; event.durationMinutes=0; event.eventStatus=EventStatus::Pending;
        Activity work; work.id=2;
        auto start=civil(QDate(2026,11,6),QTime(16,0));
        auto blocked=SchedulingEngine::calculate({event,work},{{1,2}},start);
        QVERIFY(blocked.dates.isEmpty()); QCOMPARE(blocked.pending.size(),2);
        work.calendar=CalendarType::Elapsed;
        auto elapsed=SchedulingEngine::calculate({work},{},start);
        QCOMPARE(elapsed.dates[2].finish,start.addSecs(480*60));
        work.noisy=true;
        QCOMPARE(SchedulingEngine::calculate({work},{},start).dates[2].finish,civil(QDate(2026,11,9),QTime(16,0)));
        event.eventStatus=EventStatus::Occurred; event.eventTime=start;
        QCOMPARE(SchedulingEngine::calculate({event},{},start).dates[1].start,start);
    }
    void validationAndSummary() {
        Activity parent; parent.id=1;
        Activity child; child.id=2; child.parentId=1;
        auto start=civil(QDate(2026,11,2),QTime(8,0));
        auto r=SchedulingEngine::calculate({parent,child},{},start);
        QCOMPARE(r.dates[1].start,r.dates[2].start);
        child.parentId.reset();
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SchedulingEngine::calculate({parent,child},{{1,2},{2,1}},start));
        child.type=ActivityType::Milestone;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SchedulingEngine::calculate({child},{},start));
        child.durationMinutes=0; child.parentId=2;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SchedulingEngine::calculate({child},{},start));
    }
    void partialSummaryHasNoDerivedDates() {
        Activity parent;parent.id=10;
        Activity work;work.id=1;work.parentId=10;
        Activity event;event.id=2;event.parentId=10;event.type=ActivityType::Milestone;event.durationMinutes=0;event.eventStatus=EventStatus::Pending;
        auto result=SchedulingEngine::calculate({parent,work,event},{},civil(QDate(2026,11,2),QTime(8,0)));
        QVERIFY(result.dates.contains(1));QVERIFY(!result.dates.contains(10));QCOMPARE(result.pendingTaskIds,QSet<int>{2});QVERIFY(!result.isComplete());
    }
    void subMinuteDailyLimitDoesNotStall() {
        WorkCalendar c;auto limited=c.limitedDailyHours(.01);
        auto start=civil(QDate(2026,11,2),QTime(8,0));
        auto finish=limited.addMinutes(start,1);
        QCOMPARE(finish,civil(QDate(2026,11,3),QTime(8,0,24)));
        QCOMPARE(limited.subtractMinutes(finish,1),start);
    }
};
QTEST_GUILESS_MAIN(CoreTests)
#include "core_tests.moc"
