#include <QtTest>
#include "planforge/scheduler.h"
#include "planforge/resource_allocation.h"
using namespace pf;
class CoreTests : public QObject {
    Q_OBJECT
    const QDateTime start=civil(QDate(2026,11,2),QTime(8,0));
private slots:
    void independentEstimate(){
        Activity a;a.production.mode=DurationMode::Estimate;
        auto &p=a.production;p.quantity=200;p.unit="m²";p.unitsPerCrewHour=5;
        QCOMPARE(forecastMinutes(a).value(),2400);
        p.efficiency=0.8;QCOMPARE(forecastMinutes(a).value(),3000);
        a.execution.completedQuantity=200;QVERIFY(!forecastMinutes(a));
        a.execution.remainingDurationMinutes=90;QCOMPARE(forecastMinutes(a).value(),90);
        a.execution.completedQuantity=201;QVERIFY_EXCEPTION_THROWN(forecastMinutes(a),std::invalid_argument);
        a.execution={};
        p.unitsPerCrewHour=1e-100;QVERIFY_EXCEPTION_THROWN(forecastMinutes(a),std::invalid_argument);
        p.unitsPerCrewHour=0;QVERIFY_EXCEPTION_THROWN(forecastMinutes(a),std::invalid_argument);
        p.unitsPerCrewHour=5;p.unit.clear();QVERIFY_EXCEPTION_THROWN(forecastMinutes(a),std::invalid_argument);
    }
    void continuousCrewDoesNotSplitOverLunch(){
        Resource crew;crew.id=5;crew.type=ResourceType::Crew;crew.skills={"杂工"};
        Activity a;a.id=1;a.durationMinutes=120;a.calendar=CalendarType::Elapsed;a.crewRequired=true;
        a.earliestStart=start.addSecs(3*3600);
        ScheduleModel m{{a},{},start,{},QVector<Resource>{crew}};
        auto r=SchedulingEngine::calculate(m);QVERIFY(r.isComplete());
        QCOMPARE(r.dates[1].start.time(),QTime(13,0));QCOMPARE(r.dates[1].finish.time(),QTime(15,0));
        m.tasks.first().durationMinutes=300;QCOMPARE(SchedulingEngine::calculate(m).status,ScheduleStatus::Partial);
    }
    void crewWindowWithSameSkills(){
        Resource early;early.type=ResourceType::Crew;early.id=10;early.skills={"焊接"};
        auto late=early;late.id=11;late.availableFrom=start.date().addDays(1);
        Resource gate;gate.id=12;gate.deactivationEventId=3;
        Activity free;free.id=1;free.trade="焊接";free.crewRequired=true;
        Activity urgent=free;urgent.id=2;urgent.requirements={gate.requirement()};
        Activity close;close.id=3;close.type=ActivityType::Milestone;close.durationMinutes=0;
        close.eventStatus=EventStatus::Planned;close.eventTime=start.addSecs(9*3600);
        early.availableUntil=start.date();
        ScheduleModel m{{free,urgent,close},{},start,{},QVector<Resource>{early,late,gate}};
        auto r=SchedulingEngine::calculate(m);
        QVERIFY(r.isComplete());QCOMPARE(r.crewAssignments[1],11);QCOMPARE(r.crewAssignments[2],10);
        QCOMPARE(r.dates[1].start,start.addDays(1));
    }
    void releaseAndCloseOnActualIntervals(){
        Activity a;a.id=1;a.durationMinutes=180;
        Activity gate;gate.id=2;gate.type=ActivityType::Milestone;gate.durationMinutes=0;
        gate.eventStatus=EventStatus::Planned;gate.eventTime=start.addSecs(3600);
        Resource r;r.id=4;r.deactivationEventId=2;r.occupancy=OccupancyMode::StartPhase;r.phaseMinutes=60;
        a.resources={r};
        ScheduleModel m{{a,gate},{},start};auto result=SchedulingEngine::calculate(m);
        QVERIFY(result.isComplete());QCOMPARE(result.dates[1].finish,start.addSecs(10800));
        result.occupancy[1][4].first().finish=start.addSecs(3601);
        SchedulingEngine::validate(m,{},result);QCOMPARE(result.status,ScheduleStatus::Invalid);
        m.tasks[0].resources[0].deactivationEventId.reset();
        m.tasks[0].resources[0].occupancy=OccupancyMode::UntilReleaseEvent;
        m.tasks[0].resources[0].releaseEventId=2;
        result=SchedulingEngine::calculate(m);QCOMPARE(result.status,ScheduleStatus::Partial);
        QCOMPARE(result.conflicts[1].first().code,"RELEASE_TOO_EARLY");
    }
    void invalidEarlierCandidateCannotReplaceValid(){
        Activity a;a.id=1;a.durationMinutes=60;a.crewRequired=true;
        Resource fast;fast.id=1;fast.type=ResourceType::Crew;fast.skills={a.trade};
        fast.deactivationEventId=2;
        auto slow=fast;slow.id=2;slow.availableFrom=start.date().addDays(1);slow.deactivationEventId.reset();
        Activity gate;gate.id=2;gate.type=ActivityType::Milestone;gate.durationMinutes=0;
        gate.eventStatus=EventStatus::Pending;
        ScheduleModel m{{a,gate},{},start,{},QVector<Resource>{fast,slow}};
        ScheduleOptions o;o.optimizationGoal=OptimizationGoal::Earliest;
        auto result=SchedulingEngine::calculate(m,o);
        QCOMPARE(result.status,ScheduleStatus::Partial);QCOMPARE(result.crewAssignments[1],2);
        auto forged=result;forged.crewAssignments[1]=1;forged.occupancy[1][1]=forged.occupancy[1].take(2);
        forged.forecast[1]=forged.dates[1]={start,start.addSecs(3600)};
        forged.occupancy[1][1]=forged.productiveIntervals[1]={forged.dates[1]};
        SchedulingEngine::validate(m,o,forged);QCOMPARE(forged.status,ScheduleStatus::Invalid);
        QVERIFY(result.publishable());QVERIFY(!forged.publishable());
    }
    void resolvedRequirementsFollowPool(){
        Resource crane;crane.id=9;crane.capacity=2;
        Activity a;a.id=1;a.requirements={{9,1,OccupancyMode::StartPhase,30,{}}};
        Activity b;b.id=2;b.requirements={{9,1,OccupancyMode::FullActivitySpan,0,{}}};
        ScheduleModel model{{a,b},{},start,{},QVector<Resource>{crane}};
        QCOMPARE(SchedulingEngine::calculate(model).dates[2].start,start);
        model.availableResources->first().capacity=1;
        auto result=SchedulingEngine::calculate(model);
        QCOMPARE(result.dates[2].start,start.addSecs(1800));QVERIFY(result.isComplete());
        QVERIFY(model.tasks.first().resources.isEmpty());
        model.tasks[0].requirements[0].demand=std::numeric_limits<double>::quiet_NaN();
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,SchedulingEngine::calculate(model));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,SchedulingEngine::calculate(ScheduleModel{}));
        ScheduleOptions invalid;invalid.maxCandidates=0;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,SchedulingEngine::calculate(ScheduleModel{{},{},start},invalid));
    }
    void repairCrewWithInventoryAndSpace(){
        Resource c;c.id=10;c.type=ResourceType::Crew;c.skills={"焊接","安装"};
        Resource substitute=c;substitute.id=11;substitute.skills={"安装"};
        Resource gate;gate.id=12;gate.type=ResourceType::Workface;gate.deactivationEventId=3;
        Activity free;free.id=1;free.trade="安装";free.crewRequired=true;free.durationMinutes=120;
        Activity urgent=free;urgent.id=2;urgent.trade="焊接";urgent.requirements={gate.requirement()};
        Activity close;close.id=3;close.type=ActivityType::Milestone;close.durationMinutes=0;
        close.eventStatus=EventStatus::Planned;close.eventTime=start.addSecs(7200);
        Activity next;next.id=4;next.durationMinutes=60;
        ScheduleModel m{{free,urgent,close,next},{{1,4}},start,{},QVector<Resource>{c,substitute,gate}};
        m.site.materials={{1,"焊条","包",start,2}};
        m.site.stock={{1,StockKind::Demand,1,"包",{},1},{1,StockKind::Demand,1,"包",{},2}};
        m.site.spaceChanges={{12,SpaceFlag::Accepted,true,1,{}}};
        m.site.spaceRequirements={{12,SpaceFlag::Accepted,true,4,{}}};
        ScheduleOptions limited;limited.maxCandidates=1;
        auto first=SchedulingEngine::calculate(m,limited);
        QCOMPARE(first.termination,"candidate_limit");QCOMPARE(first.verified,1);
        QCOMPARE(first.status,ScheduleStatus::Partial);QVERIFY(first.pendingTaskIds.contains(2));
        QVERIFY(!first.conflicts.value(2).isEmpty());QVERIFY(first.reservations.value(2).isEmpty());
        auto result=SchedulingEngine::calculate(m);
        QVERIFY(result.isComplete());QVERIFY(result.conflicts.isEmpty());
        QCOMPARE(result.crewAssignments.value(1),11);QCOMPARE(result.crewAssignments.value(2),10);
        QCOMPARE(result.dates[4].start,result.dates[1].finish);
        QCOMPARE(result.reservations.size(),2);QCOMPARE(result.reservations[1][1],1.);
        QCOMPARE(result.dates,SchedulingEngine::calculate(m).dates);
        for(int test=0;test<5;++test){
            auto bad=result;
            if(test==0)bad.crewAssignments[2]=11;
            if(test==1)bad.occupancy[2].clear();
            if(test==2)bad.reservations[1][1]=0;
            if(test==3)bad.actuals[1].status=ExecutionStatus::Completed;
            if(test==4)bad.forecast.remove(2);
            SchedulingEngine::validate(m,{},bad);QCOMPARE(bad.status,ScheduleStatus::Invalid);
        }
    }
    void supplyAndStateAreNotProcessEdges(){
        Activity a;a.id=1;a.durationMinutes=60;
        Resource space;space.id=5;space.type=ResourceType::Workface;a.resources={space};
        Activity gate;gate.id=2;gate.type=ActivityType::Milestone;gate.durationMinutes=0;
        gate.eventStatus=EventStatus::Planned;gate.eventTime=start.addSecs(7200);
        Activity late=gate;late.id=3;late.eventTime=start.addDays(3);
        ScheduleModel m{{a,gate,late},{{1,3}},start};
        m.site.spaceRequirements={{5,SpaceFlag::HandedOver,true,1,{}}};
        m.site.spaceChanges={{5,SpaceFlag::HandedOver,true,0,start},{5,SpaceFlag::HandedOver,true,3,{}}};
        m.site.materials={{1,"材料","包",start,2}};
        m.site.stock={{1,StockKind::Demand,2,"包",{},1},{1,StockKind::Expected,3,"包",{},3},{1,StockKind::Expected,1,"包",{},2}};
        auto run=[&]{return SchedulingEngine::calculate(m);};
        QCOMPARE(run().dates[1].start,start);
        m.site.stock[0].quantity=3;QCOMPARE(run().dates[1].start,gate.eventTime);
        m.site.spaceChanges.append({5,SpaceFlag::HandedOver,false,0,start});
        QVERIFY(run().pendingTaskIds.contains(1));
        m.site.spaceChanges.append({5,SpaceFlag::HandedOver,true,0,start.addSecs(10800)});
        QCOMPARE(run().dates[1].start,start.addSecs(10800));
    }
    void smallWindowOracle(){
        // Exhaust all non-overlapping whole-hour placements on a single machine.
        for(int a=1;a<=3;++a)for(int b=1;b<=3;++b)for(int end=b;end<=4;++end){
            int optimum=99;
            for(int i=0;i<=6-a;++i)for(int j=0;j<=end-b;++j)
                if(i+a<=j || j+b<=i)optimum=std::min(optimum,std::max(i+a,j+b));
            Resource machine;machine.id=1;Resource gate;gate.id=2;gate.deactivationEventId=3;
            Activity x;x.id=1;x.durationMinutes=a*60;x.calendar=CalendarType::Elapsed;x.resources={machine};
            Activity y=x;y.id=2;y.durationMinutes=b*60;y.resources.append(gate);
            Activity close;close.id=3;close.type=ActivityType::Milestone;close.durationMinutes=0;
            close.eventTime=start.addSecs(3600*end);close.eventStatus=EventStatus::Planned;
            ScheduleOptions o;o.optimizationGoal=OptimizationGoal::Earliest;
            auto r=SchedulingEngine::calculate({x,y,close},{},start,{},std::nullopt,o);
            QVERIFY(r.isComplete());QVERIFY(r.violations.isEmpty());
            QCOMPARE(std::max(r.dates[1].finish,r.dates[2].finish),start.addSecs(3600*optimum));
        }
    }
    void boundedSearch(){
        Activity task;task.id=1;task.durationMinutes=480*100;
        ScheduleModel m{{task},{},start};ScheduleOptions o;o.maxIterations=20;
        auto limited=SchedulingEngine::calculate(m,o);
        QCOMPARE(limited.termination,"iteration_limit");QVERIFY(!limited.publishable());
        o.maxIterations=100000;o.horizonDays=4;
        QCOMPARE(SchedulingEngine::calculate(m,o).termination,"horizon_limit");
        std::atomic_bool cancel=true;o.cancelRequested=&cancel;
        QCOMPARE(SchedulingEngine::calculate(m,o).status,ScheduleStatus::Cancelled);
        o.horizonDays=366;cancel=false;
        QVERIFY(SchedulingEngine::calculate(m,o).isComplete());
    }
    void historicalQuantityAndSummaryAudit(){
        Resource r;r.id=9;r.capacity=2;
        Activity a;a.id=1;a.parentId=3;a.resources={r};
        a.execution.status=ExecutionStatus::Completed;a.execution.actualStart=start;a.execution.actualFinish=start.addSecs(3600);
        a.execution.actualOccupancy[9]={{start,a.execution.actualFinish}};a.execution.actualDemand[9]=1.5;
        Activity b=a;b.id=2;Activity group;group.id=3;
        ScheduleModel m{{a,b,group},{},start};auto result=SchedulingEngine::calculate(m);
        QVERIFY(result.isComplete());QVERIFY(!result.historicalConflicts.isEmpty());
        result.dates[3].finish=start;SchedulingEngine::validate(m,{},result);QCOMPARE(result.status,ScheduleStatus::Invalid);
    }
    void requireSingleDefinition(){
        Activity a;a.id=1;Resource r;r.id=7;a.resources={r};
        ScheduleModel m{{a},{},start,{},QVector<Resource>{}};
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,SchedulingEngine::calculate(m));
        m.availableResources=QVector<Resource>{r,r};
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,SchedulingEngine::calculate(m));
        m.availableResources.reset();a.id=2;a.resources[0].capacity=2;m.tasks.append(a);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,SchedulingEngine::calculate(m));
        m.tasks.removeLast();m.tasks.first().resources.append(r);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,SchedulingEngine::calculate(m));
    }
    void downstreamRelease(){
        Activity a;a.id=1;a.durationMinutes=60;Resource r;r.id=4;
        Activity b=a;b.id=2;Activity event=b;event.id=3;event.type=ActivityType::Milestone;event.durationMinutes=0;
        Activity other=a;other.id=4;other.resources={r};
        r.occupancy=OccupancyMode::UntilReleaseEvent;r.releaseEventId=3;a.resources={r};
        ScheduleModel m{{a,b,event,other},{{1,2},{2,3}},start};
        auto result=SchedulingEngine::calculate(m);
        QVERIFY(result.isComplete());
        QCOMPARE(result.occupancy[1][4].first().finish,start.addSecs(7200));
        QCOMPARE(result.dates[4].start,start.addSecs(7200));
        m.tasks[1].resources=other.resources;
        auto locked=SchedulingEngine::calculate(m);
        QVERIFY(!locked.isComplete());QVERIFY(!locked.dates.contains(4));
    }
    void phaseWindows(){
        Activity a;a.id=1;a.durationMinutes=240;a.calendar=CalendarType::Elapsed;
        Resource crane;crane.id=1;Activity b=a;b.id=2;a.resources={crane};
        crane.occupancy=OccupancyMode::FinishPhase;crane.phaseMinutes=60;b.resources={crane};
        auto result=SchedulingEngine::calculate({a,b},{},start);
        QCOMPARE(result.dates[2].start,start.addSecs(3600));
        b.resources.first().activationEventId=3;
        Activity gate;gate.id=3;gate.type=ActivityType::Milestone;gate.durationMinutes=0;
        gate.eventStatus=EventStatus::Occurred;gate.eventTime=start.addSecs(14400);
        QCOMPARE(SchedulingEngine::calculate({b,gate},{},start).dates[2].start,start.addSecs(3600));
    }
    void verifyOtherHardRulesInDiagnostic(){
        ScheduleOptions o;o.resourceLevelingMode=ResourceLevelingMode::AllowOverload;
        Activity a;a.id=1;Activity b=a;b.id=2;
        ScheduleModel m{{a,b},{{1,2}},start};auto r=SchedulingEngine::calculate(m,o);
        r.forecast[2]=r.dates[2]=r.dates[1];r.productiveIntervals[2]=r.productiveIntervals[1];
        SchedulingEngine::validate(m,o,r);QCOMPARE(r.status,ScheduleStatus::Invalid);
    }
    void repairScarceMorning(){
        Activity free;free.id=1;free.priority=99;free.durationMinutes=180;
        Resource shared;shared.id=1;free.resources={shared};
        Activity urgent=free;urgent.id=2;urgent.priority=5;
        Resource gate;gate.id=2;gate.deactivationEventId=3;urgent.resources.append(gate);
        Activity close;close.id=3;close.type=ActivityType::Milestone;close.durationMinutes=0;
        close.eventStatus=EventStatus::Planned;close.eventTime=start.addSecs(14400);
        ScheduleModel model{{free,urgent,close},{},start};
        auto result=SchedulingEngine::calculate(model);
        QVERIFY(result.isComplete());QCOMPARE(result.dates[2].start,start);
        QCOMPARE(result.dates[1].start,result.dates[2].finish);
    }

    void phasesAndExplicitReleaseUseHalfOpenSpans(){
        auto start=civil(QDate(2026,11,2),QTime(8,0));Resource pump;pump.id=5;pump.type=ResourceType::Equipment;
        Activity work;work.id=1;work.resources={pump};Activity next=work;next.id=2;next.durationMinutes=30;
        Activity gate;gate.id=3;gate.type=ActivityType::Milestone;gate.durationMinutes=0;gate.eventStatus=EventStatus::Planned;gate.eventTime=start.addDays(1);
        auto run=[&]{return SchedulingEngine::calculate({work,next,gate},{},start);};auto &demand=work.resources.first();
        demand.occupancy=OccupancyMode::StartPhase;demand.phaseMinutes=60;QCOMPARE(run().dates[2].start,start.addSecs(3600));
        demand.occupancy=OccupancyMode::FinishPhase;QCOMPARE(run().occupancy[1][5].first().start.time(),QTime(16,0));QCOMPARE(run().dates[2].start,start);
        demand.occupancy=OccupancyMode::UntilReleaseEvent;demand.releaseEventId=3;
        auto result=run();QCOMPARE(result.status,ScheduleStatus::Feasible);QCOMPARE(result.dates[2].start,gate.eventTime);
        gate.eventStatus=EventStatus::Pending;gate.eventTime={};QVERIFY(run().pendingTaskIds.contains(2));
        demand.releaseEventId=1;QVERIFY_THROWS_EXCEPTION(std::invalid_argument,run());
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
        QCOMPARE(run().dates[2].start,gate.eventTime);work.resources[0].dailyCapacity[start.date()]=1;lunch.resources[0].dailyCapacity[start.date()]=1;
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
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,SchedulingEngine::calculate(model));
        model.availableResources->append(required);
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
        QCOMPARE(overloaded.status,ScheduleStatus::Infeasible);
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
    void microCapacityBoundary(){
        const auto begin=civil(QDate(2026,11,2),QTime(8,0));
        const Span window{begin,begin.addSecs(3600)};
        const QVector<Allocation> rows{{begin,begin.addSecs(3600),1e-10,1}};
        QVERIFY(capacityBlockers(rows,window,1e-10,2e-10).isEmpty());
        QVERIFY(!capacityBlockers(rows,window,1e-10,1.5e-10).isEmpty());
        // A zero-capacity limit never absorbs even a micro positive demand.
        const QVector<Allocation> emptyLoad{{begin,begin.addSecs(3600),0.0,2}};
        QVERIFY(!capacityBlockers(emptyLoad,window,1e-10,0).isEmpty());
    }
};

QTEST_GUILESS_MAIN(CoreTests)
#include "core_tests.moc"
