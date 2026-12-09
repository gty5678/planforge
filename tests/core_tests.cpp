#include <QtTest>
#include "planforge/scheduler.h"
#include "planforge/resource_allocation.h"
using namespace pf;
class CoreTests : public QObject {
    Q_OBJECT
private slots:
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
        QVERIFY(overloaded.isComplete());
        QCOMPARE(overloaded.dates[1].start,start);
        QVERIFY(overloaded.reasons[1].contains(QStringLiteral("允许资源超负荷")));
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
        QCOMPARE(stable.pendingTaskIds,QSet<int>{2});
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
