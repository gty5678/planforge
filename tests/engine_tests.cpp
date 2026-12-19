#include "../src/engine_internal.h"
#include "planforge/resource_allocation.h"
#include "planforge/paths.h"
#include "planforge/templates.h"
#include "planforge/result_codec.h"
#include <QtTest>

using namespace pf;
class EngineTests:public QObject {
    Q_OBJECT
    const QDateTime start=civil(QDate(2026,11,2),QTime(8,0));
    Activity task(int id,int minutes=60){
        Activity a;a.id=id;a.durationMinutes=minutes;return a;
    }
    Resource crew(int id){
        Resource r;r.id=id;r.type=ResourceType::Crew;r.skills={"杂工"};return r;
    }
private slots:
    void methodPreferenceScope(){
        ScheduleResult a,b;
        a.status=b.status=ScheduleStatus::Partial;
        a.preferences=1;
        a.pendingTaskIds={1};b.pendingTaskIds={2};
        for(auto goal:{OptimizationGoal::Earliest,OptimizationGoal::Stable,OptimizationGoal::Continuity}){
            QVERIFY(!engine::better(a,b,goal));QVERIFY(!engine::better(b,a,goal));
        }
        b.pendingTaskIds=a.pendingTaskIds;
        QVERIFY(engine::better(a,b,OptimizationGoal::Earliest));
        a.objectives.switches=1;
        QVERIFY(engine::better(b,a,OptimizationGoal::Continuity));
        a.objectives.startDeviationMs=0;a.objectives.finishDeviationMs=0;
        b.objectives.startDeviationMs=1000;b.objectives.finishDeviationMs=0;
        QVERIFY(engine::better(a,b,OptimizationGoal::Stable));
        auto t=task(1);
        t.methods[1].name="A";t.methods[2].name="B";t.previousMethod=2;
        ScheduleOptions options;options.maxCandidates=1;
        ScheduleModel m{{t},{},start};
        QCOMPARE(SchedulingEngine::calculate(m,options).methods.value(1),2);
        m.tasks[0].selection={ModePolicy::Prefer,1};
        QCOMPARE(SchedulingEngine::calculate(m,options).methods.value(1),1);
    }
    void fieldBoundary(){
        auto friday=civil(QDate(2026,12,11),QTime(11,0));
        ScheduleModel m{{task(1,120)},{},friday};
        ScheduleOptions options;options.statusDate=QDate(2026,12,12);
        auto &x=m.tasks.first().execution;
        x.status=ExecutionStatus::Completed;x.actualStart=friday;x.actualFinish=friday.addSecs(3*3600);
        QCOMPARE(SchedulingEngine::calculate(m,options).dates[1].finish,x.actualFinish);
        x.actualFinish=civil(options.statusDate,QTime(8,0));
        QCOMPARE(SchedulingEngine::calculate(m,options).dates[1].finish,x.actualFinish);
        x.actualFinish=x.actualFinish.addSecs(60);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,SchedulingEngine::calculate(m,options));
        x.actualFinish=friday.addSecs(10800);
        options.statusDate=friday.date();
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,SchedulingEngine::calculate(m,options));
    }
    void fieldSuspension(){
        auto monday=civil(QDate(2026,12,7),QTime(8,0));
        ScheduleModel model{{task(1,240)},{},monday};
        ScheduleOptions options;options.statusDate=monday.date().addDays(1);
        auto &x=model.tasks.first().execution;
        x.status=ExecutionStatus::Suspended;x.actualStart=monday;x.remainingDurationMinutes=120;
        auto run=[&]{return SchedulingEngine::calculate(model,options);};
        QVERIFY(run().pendingTaskIds.contains(1));
        x.resumeAt=monday.addDays(2);
        QCOMPARE(run().forecast[1].start,x.resumeAt);
        x.resumeAt={};x.remainingDurationMinutes.reset();x.status=ExecutionStatus::Completed;
        x.actualFinish=monday.addSecs(7200);
        auto result=run();QVERIFY(!result.forecast.contains(1));
        QCOMPARE(result.dates[1].finish,x.actualFinish);
    }
    void installationCrews(){
        auto a=task(1,240),b=task(2,240);a.trade=b.trade="安装";
        a.setCrewPolicy(Activity::CrewPolicy::Shared);b.setCrewPolicy(Activity::CrewPolicy::None);
        auto monday=civil(QDate(2026,12,7),QTime(8,0));
        ScheduleModel m{{a,b},{},monday};
        auto c=crew(1);c.skills={"安装"};c.enabled=false;
        m.availableResources=QVector<Resource>{c};
        QCOMPARE(SchedulingEngine::calculate(m,{}).pendingTaskIds.size(),1);
        m.availableResources->first().enabled=true;
        QCOMPARE(SchedulingEngine::calculate(m,{}).dates[1].finish.time(),QTime(12,0));
        QVERIFY(!m.tasks[1].needsSharedCrew());
        m.tasks[1].setCrewPolicy(Activity::CrewPolicy::Shared);
        auto r=SchedulingEngine::calculate(m,{});
        QVERIFY(r.dates[1].start!=r.dates[2].start);
        c.id=2;c.enabled=true;m.availableResources->append(c);
        r=SchedulingEngine::calculate(m,{});
        for(int id:{1,2})QCOMPARE(r.dates[id].finish.time(),QTime(12,0));
    }
    void progressiveCrewPolicies(){
        auto a=task(1,240),b=task(2,240),c=task(3,120);
        a.setCrewPolicy(Activity::CrewPolicy::Shared);
        b.setCrewPolicy(Activity::CrewPolicy::Independent);
        c.setCrewPolicy(Activity::CrewPolicy::None);
        auto other=crew(1);other.skills={"木工"};
        const auto monday=civil(QDate(2026,12,7),QTime(8,0));
        ScheduleModel model{{a,b,c},{},monday};
        model.availableResources=QVector<Resource>{other};
        const auto result=SchedulingEngine::calculate(model,{});
        QCOMPARE(result.pendingTaskIds.size(),1);
        QVERIFY(result.pendingTaskIds.contains(1));
        QCOMPARE(result.forecast.value(2).start,monday);
        QCOMPARE(result.forecast.value(3).start,monday);
    }
    void exhaustedBudgetAndCancellation(){
        ScheduleModel m{{task(1)},{},start};
        m.site.materials={{1,"砂","袋",start,2}};
        m.site.stock={{1,StockKind::Demand,1,"袋",{},1},{1,StockKind::Demand,1,"袋",{},1}};
        ScheduleOptions options;options.maxIterations=1;
        auto limited=SchedulingEngine::calculate(m,options);
        QCOMPARE(limited.termination,"iteration_limit");
        QCOMPARE(limited.search.maxIterations,1);
        QVERIFY(!limited.publishable());
        std::atomic_bool stop=true;
        options.cancelRequested=&stop;
        auto cancelled=SchedulingEngine::calculate(m,options);
        QCOMPARE(cancelled.status,ScheduleStatus::Cancelled);
        QCOMPARE(cancelled.search.maxIterations,1);
        QVERIFY(cancelled.reservations.isEmpty());
        stop=false;options.maxIterations=10000;
        QVERIFY(SchedulingEngine::calculate(m,options).isComplete());
    }
    void independentStages(){
        auto a=task(1),b=task(2);
        a.parentId=b.parentId=3;
        ScheduleModel m{{a,b,task(3)},{{1,2}},start};
        engine::Compiled g(SchedulingEngine::normalize(m));
        QCOMPARE(g.leafOrder,QVector<int>({1,2}));
        QCOMPARE(g.outgoing.value(1),QVector<int>{2});
        auto r=engine::serial(g,m.dependencies,{},false,{});
        r.dates.remove(3);
        engine::summarizeWbs(g,r);
        QCOMPARE(r.dates[3].finish,start.addSecs(7200));
        SchedulingEngine::validate(m,{},r);
        QVERIFY(r.isComplete());
        QCOMPARE(engine::evaluate(g,{},r).finish,r.dates[3].finish);
        auto pool=crew(5);
        Allocations busy{{5,{{start,start.addSecs(3600),1,77}}}};
        auto slot=earliestResourceSlot(m.calendar,a,start,{pool},busy,{});
        QCOMPARE(slot.conflicts.first().blockers,QVector<int>{77});
        QCOMPARE(slot.dates.start,start.addSecs(3600));
    }
    void selectedConstraints(){
        auto a=task(1),b=task(2,180),c=task(3);
        b.crewRequired=c.crewRequired=true;
        ScheduleModel m{{a,b,c},{{1,3}},start,{},QVector<Resource>{crew(10)}};
        m.site.materials={{2,"钢材","吨",start,0}};
        m.site.stock={{2,StockKind::Expected,2,"吨",start.addSecs(7200),0},{2,StockKind::Demand,1,"吨",{},3}};
        auto r=SchedulingEngine::calculate(m);
        QVERIFY(r.isComplete());
        QCOMPARE(r.forecast[3].start,start.addSecs(10800));
        QMap<QString,bool> binding;
        for(const auto &cause:r.causes.value(3))binding[cause.code]=cause.binding;
        QVERIFY(binding.contains("FS") && !binding["FS"]);
        QVERIFY(binding.contains("MATERIAL_READY") && !binding["MATERIAL_READY"]);
        QVERIFY(binding["CAPACITY"]);
        QCOMPARE(r.usage[10].bindingCount,1);
        QCOMPARE(r.usage[10].utilization.value(),1.);
        QCOMPARE(r.timeline.size(),4);
        auto chain=criticalPath(m,r);
        QVERIFY(chain.drivingLinks.contains({2,3,"resource"}));
        QVERIFY(!chain.taskIds.contains(1));
        QVERIFY(!m.tasks.last().assignedCrew);
        // Equal dates alone do not establish a capacity constraint.
        m.tasks.last().earliestStart=r.dates[3].start;
        auto free=SchedulingEngine::calculate(m);
        QVERIFY(criticalPath(m,free).drivingLinks.empty());
        auto bytes=encodeSchedule(r);
        auto loaded=decodeSchedule(bytes);
        QCOMPARE(encodeSchedule(loaded),bytes);
        QByteArray malformed;
        QDataStream stream(&malformed,QIODevice::WriteOnly);
        stream.setVersion(QDataStream::Qt_6_0);
        stream<<quint32(1)<<ScheduleStatus::Feasible<<quint32(0xffffffff);
        auto invalid=QCryptographicHash::hash(malformed,QCryptographicHash::Sha256)+malformed;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,decodeSchedule(invalid));
        bytes.chop(1);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,decodeSchedule(bytes));
    }
    void spaceAndCalendar(){
        auto a=task(1),b=task(2);
        b.crewRequired=true;
        auto team=crew(9);
        Resource space;space.id=8;space.type=ResourceType::Workface;
        ScheduleModel m{{a,b},{},start,{},QVector<Resource>{space,team}};
        m.site.spaceRequirements={{8,SpaceFlag::Accessible,true,2,{}}};
        m.site.spaceChanges={{8,SpaceFlag::Accessible,true,1,{}}};
        auto r=SchedulingEngine::calculate(m);
        QVERIFY(criticalPath(m,r).drivingLinks.contains({1,2,"space"}));
        QCOMPARE(r.timeline.first().flag.value(),SpaceFlag::Accessible);
        m.availableResources->last().availabilityExceptions[start.date()]=false;
        auto later=SchedulingEngine::calculate(m);
        QVERIFY(std::any_of(later.causes[2].cbegin(),later.causes[2].cend(),[](auto &c){
            return c.binding && c.code=="CREW_CALENDAR" && c.resourceId==9;
        }));
    }
    void capacityAndIdle(){
        auto a=task(1),b=task(2),c=task(3);
        a.crewRequired=b.crewRequired=c.crewRequired=true;
        auto team=crew(8);team.capacity=2;
        ScheduleModel m{{a,b,c},{},start,{},QVector<Resource>{team}};
        auto r=SchedulingEngine::calculate(m);
        QCOMPARE(r.usage[8].peak,2.);
        QCOMPARE(r.usage[8].utilization.value(),0.75);
        QCOMPARE(r.causes[3].first().blockers,QVector<int>({1,2}));
        m.tasks.removeLast();
        m.projectStart=start.addDays(4);
        m.tasks[0].durationMinutes=420;
        m.tasks[1].earliestStart=start.addDays(7);
        ScheduleOptions o;o.requiredFinish=start.date().addDays(4);
        auto weekend=SchedulingEngine::calculate(m,o);
        QCOMPARE(weekend.objectives.crewIdleMs.value(),3600000);
        QCOMPARE(weekend.objectives.lateDays.value(),3);
        QVERIFY(!weekend.objectives.crewChanges);
        QVERIFY(weekend.search.fallback);
        m.calendar.weekendWorking=true;
        o.crewMaxConsecutiveDays=1;
        // Friday is followed by a mandatory rest day on Saturday.
        m.tasks[1].earliestStart=start.addDays(6);
        auto rest=SchedulingEngine::calculate(m,o);
        QCOMPARE(rest.objectives.crewIdleMs.value(),3600000);
    }
    void strategies(){
        auto a=task(1);
        a.crewRequired=true;a.previousCrewId=8;
        a.previousDates=Span{start.addDays(1),start.addDays(1).addSecs(3600)};
        auto old=crew(8);
        old.availableFrom=start.date().addDays(1);
        ScheduleModel m{{a},{},start,{},QVector<Resource>{old,crew(9)}};
        auto stable=SchedulingEngine::calculate(m);
        QCOMPARE(stable.objectives.startDeviationMs.value(),0);
        QCOMPARE(stable.objectives.crewChanges.value(),0);
        ScheduleOptions options;options.optimizationGoal=OptimizationGoal::Earliest;
        auto fast=SchedulingEngine::calculate(m,options);
        QCOMPARE(fast.objectives.finishDeviationMs.value(),86400000);
        QCOMPARE(fast.objectives.crewChanges.value(),1);
        QVERIFY(engine::better(stable,fast,OptimizationGoal::Stable));
        QVERIFY(engine::better(fast,stable,OptimizationGoal::Earliest));
        auto invalid=fast;invalid.status=ScheduleStatus::Invalid;
        QVERIFY(!engine::better(invalid,stable,OptimizationGoal::Earliest));
        auto partial=fast;partial.status=ScheduleStatus::Partial;
        QVERIFY(!engine::better(partial,stable,OptimizationGoal::Earliest));
        partial.pendingTaskIds={1};partial.objectives.pending=1;
        auto alternative=partial;alternative.pendingTaskIds={2};
        alternative.objectives.pendingPenalty=100;
        QVERIFY(engine::better(partial,alternative,OptimizationGoal::Stable));
    }
    void executionIntervalValidation(){
        ActivityExecution base;
        base.status=ExecutionStatus::InProgress;
        base.actualStart=start;
        auto ok=[&](const ActivityExecution &x,QDateTime boundary={}){
            try{x.validate(boundary);}catch(const std::exception &error){QFAIL(error.what());}
        };
        auto fails=[&](const ActivityExecution &x,const QString &message,QDateTime boundary={}){
            try{x.validate(boundary);QFAIL("missing diagnostic");}
            catch(const std::invalid_argument &error){QCOMPARE(QString::fromUtf8(error.what()),message);}
        };
        ok(base);
        auto occupied=base;
        occupied.actualWorkIntervals={{start,start.addSecs(3600)},{start.addSecs(3600),start.addSecs(7200)}};
        ok(occupied);
        auto overlapping=base;
        overlapping.actualWorkIntervals={{start,start.addSecs(3600)},{start.addSecs(1800),start.addSecs(5400)}};
        fails(overlapping,QStringLiteral("实际工作区间须有序、不重叠且在实绩范围内"));
        auto reversed=base;
        reversed.actualWorkIntervals={{start.addSecs(3600),start}};
        fails(reversed,QStringLiteral("实际工作区间须有序、不重叠且在实绩范围内"));
        auto beyondBoundary=base;
        beyondBoundary.actualWorkIntervals={{start,start.addSecs(3*3600)}};
        fails(beyondBoundary,QStringLiteral("实际工作区间须有序、不重叠且在实绩范围内"),start.addSecs(7200));
        auto completed=base;
        completed.status=ExecutionStatus::Completed;
        completed.actualFinish=start.addSecs(3600);
        completed.actualWorkIntervals={{start,start.addSecs(3600)}};
        ok(completed);
        auto beyondFinish=completed;
        beyondFinish.actualWorkIntervals={{start,start.addSecs(5400)}};
        fails(beyondFinish,QStringLiteral("实际工作区间须有序、不重叠且在实绩范围内"));
        auto noStart=base;
        noStart.status=ExecutionStatus::NotStarted;
        noStart.actualStart={};
        noStart.actualWorkIntervals.clear();
        noStart.actualOccupancy[5]={{start,start.addSecs(3600)}};
        fails(noStart,QStringLiteral("未开工不能填报施工记录"));
        auto demandFirst=noStart;
        demandFirst.actualDemand[5]=0;
        fails(demandFirst,QStringLiteral("实际占用量无效"));
        auto sameResourceOverlap=base;
        sameResourceOverlap.actualOccupancy[5]={{start,start.addSecs(7200)},{start.addSecs(5400),start.addSecs(10800)}};
        fails(sameResourceOverlap,QStringLiteral("实际工作区间须有序、不重叠且在实绩范围内"));
        auto differentResources=base;
        differentResources.actualOccupancy[5]={{start,start.addSecs(7200)}};
        differentResources.actualOccupancy[6]={{start.addSecs(5400),start.addSecs(10800)}};
        ok(differentResources);
        auto duplicateCrew=base;
        duplicateCrew.actualCrewId=5;
        duplicateCrew.actualOccupancy[5]={{start,start.addSecs(3600)}};
        fails(duplicateCrew,QStringLiteral("实际占用资源无效或重复"));
        auto badOccupancyId=base;
        badOccupancyId.actualOccupancy[0]={{start,start.addSecs(3600)}};
        fails(badOccupancyId,QStringLiteral("实际占用资源无效或重复"));
        auto badDemand=base;
        badDemand.actualDemand[5]=1;
        fails(badDemand,QStringLiteral("实际占用量无效"));
        auto zeroDemand=base;
        zeroDemand.actualOccupancy[5]={{start,start.addSecs(3600)}};
        zeroDemand.actualDemand[5]=0;
        fails(zeroDemand,QStringLiteral("实际占用量无效"));
        auto emptyOccupancyDemand=base;
        emptyOccupancyDemand.actualOccupancy[5]={};
        emptyOccupancyDemand.actualDemand[5]=1;
        fails(emptyOccupancyDemand,QStringLiteral("实际占用量无效"));
    }
    void modelTokenTable(){
        auto check=[&](auto value,const char *text,auto decodeFn){
            const QString expected=QString::fromLatin1(text);
            QCOMPARE(pf::token(value),expected);
            QCOMPARE(decodeFn(expected),value);
        };
        check(PathNodeType::Junction,"junction",pf::pathNodeType);
        check(PathNodeType::Entrance,"entrance",pf::pathNodeType);
        check(PathNodeType::Loading,"loading",pf::pathNodeType);
        check(PathNodeType::Elevator,"elevator",pf::pathNodeType);
        check(PathNodeType::Stair,"stair",pf::pathNodeType);
        check(PathNodeType::Workface,"workface",pf::pathNodeType);
        check(PathDirection::TwoWay,"two_way",pf::pathDirection);
        check(PathDirection::Forward,"forward",pf::pathDirection);
        check(StepRole::Prerequisite,"prerequisite",pf::stepRole);
        check(StepRole::Execution,"execution",pf::stepRole);
        check(StepRole::Postcondition,"postcondition",pf::stepRole);
        check(StepRole::Output,"output",pf::stepRole);
        check(OptimizationGoal::Stable,"stable",pf::optimizationGoal);
        check(OptimizationGoal::Earliest,"earliest",pf::optimizationGoal);
        check(OptimizationGoal::Continuity,"continuity",pf::optimizationGoal);
        check(ResourceLevelingMode::Delay,"delay",pf::resourceLevelingMode);
        check(ResourceLevelingMode::AllowOverload,"allow_overload",pf::resourceLevelingMode);
        check(ResourceType::Resource,"resource",pf::resourceType);
        check(ResourceType::Crew,"crew",pf::resourceType);
        check(ResourceType::Workface,"workface",pf::resourceType);
        check(ResourceType::Access,"access",pf::resourceType);
        check(ResourceType::Equipment,"equipment",pf::resourceType);
        check(ResourceType::Inspector,"inspector",pf::resourceType);
        check(CalendarType::Working,"working",pf::calendarType);
        check(CalendarType::Elapsed,"elapsed",pf::calendarType);
        check(ActivityType::Construction,"work",pf::activityType);
        check(ActivityType::Logistics,"logistics",pf::activityType);
        check(ActivityType::Waiting,"wait",pf::activityType);
        check(ActivityType::Inspection,"inspection",pf::activityType);
        check(ActivityType::Milestone,"milestone",pf::activityType);
        check(EventStatus::Derived,"derived",pf::eventStatus);
        check(EventStatus::Pending,"pending",pf::eventStatus);
        check(EventStatus::Planned,"planned",pf::eventStatus);
        check(EventStatus::Occurred,"occurred",pf::eventStatus);
        check(LagCalendar::Workday,"workday",pf::lagCalendar);
        check(LagCalendar::CalendarDay,"calendar_day",pf::lagCalendar);
        check(SpatialOccupancy::Normal,"normal",pf::spatialOccupancy);
        check(SpatialOccupancy::Reduce,"reduce",pf::spatialOccupancy);
        check(SpatialOccupancy::Close,"close",pf::spatialOccupancy);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,pf::pathNodeType("Junction"));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,pf::lagCalendar("calendar-day"));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,pf::resourceType("unknown"));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,pf::token(static_cast<PathNodeType>(99)));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,pf::token(static_cast<EventStatus>(99)));
        try{pf::pathDirection("Unknown");QFAIL("missing diagnostic");}
        catch(const std::invalid_argument &error){QCOMPARE(QString::fromUtf8(error.what()),QStringLiteral("未知领域值: Unknown"));}
        try{pf::token(static_cast<StepRole>(99));QFAIL("missing diagnostic");}
        catch(const std::invalid_argument &error){QCOMPARE(QString::fromUtf8(error.what()),QStringLiteral("未知领域枚举值"));}
    }
    void realLocations(){
        Resource left;left.id=10;left.type=ResourceType::Workface;
        auto right=left;right.id=11;
        auto a=task(1),b=task(2),c=task(3);
        a.crewRequired=b.crewRequired=c.crewRequired=true;
        a.requirements=c.requirements={left.requirement()};b.requirements={right.requirement()};
        ScheduleModel m{{a,b,c},{},start,{},QVector<Resource>{left,right,crew(8)}};
        ScheduleOptions o;o.optimizationGoal=OptimizationGoal::Continuity;
        auto grouped=SchedulingEngine::calculate(m,o);
        auto serial=SchedulingEngine::calculate(m);
        QCOMPARE(grouped.objectives.switches,1);
        QCOMPARE(serial.objectives.switches,2);
        QVERIFY(!grouped.objectives.locationProxy);
        QVERIFY(engine::better(grouped,serial,o.optimizationGoal));
        QVERIFY(m.dependencies.isEmpty());
    }
};
QTEST_GUILESS_MAIN(EngineTests)
#include "engine_tests.moc"
