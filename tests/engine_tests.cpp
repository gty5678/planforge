#include "../src/engine_profile.h"
#include <QScopedValueRollback>
#include <random>
#include "../src/engine_internal.h"
#include "../src/alns_internal.h"
#include "planforge/resource_allocation.h"
#include "planforge/paths.h"
#include "planforge/templates.h"
#include "planforge/result_codec.h"
#include "planforge/site_conditions.h"
#include <QtTest>
#include <limits>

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
    void modeReleaseFairness(){
        auto a=task(1),b=task(2),c=task(3,0);
        a.calendar=b.calendar=CalendarType::Elapsed;
        c.type=ActivityType::Milestone;
        Resource equipment;
        equipment.id=4;equipment.type=ResourceType::Equipment;
        auto hold=equipment;
        hold.occupancy=OccupancyMode::UntilReleaseEvent;hold.releaseEventId=3;
        a.resources={hold};
        b.methods[1].name="blocked";b.methods[1].requirements={equipment.requirement()};
        b.methods[2].name="free";
        ScheduleModel m{{a,b,c},{{1,2},{2,3}},start,{},QVector<Resource>{equipment}};
        ScheduleOptions o;
        o.optimizationGoal=OptimizationGoal::Earliest;
        for(auto profile:{SearchProfile::Legacy,SearchProfile::Portfolio,SearchProfile::Alns}){
            o.profile=profile;
            for(int limit:{1,2,3,32}){
                o.maxCandidates=limit;
                auto r=SchedulingEngine::calculate(m,o);
                QVERIFY(r.candidates<=limit);
                if(limit==1){QVERIFY(!r.publishable());continue;}
                if(limit==2){QCOMPARE(r.candidates,2);QCOMPARE(r.verified,1);}
                QVERIFY(r.isComplete());
                QCOMPARE(r.methods.value(2),2);
                QVERIFY(!r.occupancy[1][4].isEmpty());
                QCOMPARE(r.occupancy[1][4].last().finish,r.dates[3].start);
                QVERIFY(!r.occupancy[2].contains(4));
                SchedulingEngine::validate(m,o,r);
                QVERIFY(r.violations.isEmpty());
            }
        }
        std::atomic_bool stop=false;
        o.cancelRequested=&stop;
        o.progress=[&](const char *,int count,int){if(count==1)stop=true;};
        QCOMPARE(SchedulingEngine::calculate(m,o).status,ScheduleStatus::Cancelled);
        stop=false;o.progress={};o.maxCandidates=2;
        QVERIFY(SchedulingEngine::calculate(m,o).isComplete());
        m.tasks[1].selection={ModePolicy::Locked,1};
        auto locked=SchedulingEngine::calculate(m,o);
        QCOMPARE(locked.status,ScheduleStatus::Partial);
        QCOMPARE(locked.verified,1);
        QCOMPARE(locked.combinations,1);
    }
    void milestoneFloat(){
        auto a=task(1,120),b=task(2,0),c=task(3,300);
        a.calendar=c.calendar=CalendarType::Elapsed;
        b.type=ActivityType::Milestone;
        auto friday=civil(QDate(2026,11,6),QTime(16,0));
        auto monday=start.addDays(7);
        ScheduleModel m{{a,b,c},{{1,2}},friday};
        ScheduleOptions o;
        o.optimizationGoal=OptimizationGoal::Earliest;o.profile=SearchProfile::Portfolio;
        for(int delay:{0,24}){
            if(delay)m.tasks[2].earliestStart=friday.addDays(1);
            auto r=SchedulingEngine::calculate(m,o);
            QCOMPARE(r.dates[1].finish,friday.addSecs(7200));
            QCOMPARE(r.dates[2].start,monday);
            QCOMPARE(r.dates[3].finish,friday.addSecs((5+delay)*3600));
            QCOMPARE(r.objectives.finish,monday);
            QVERIFY(r.search.totalFloatMs.isEmpty());
            QCOMPARE(r.candidates,1);
        }
        m.calendar.exceptions[monday.date()]=false;
        auto r=SchedulingEngine::calculate(m,o);
        QCOMPARE(r.dates[2].start,monday.addDays(1));
        QVERIFY(r.search.totalFloatMs.isEmpty());
        m.tasks[1].calendar=CalendarType::Elapsed;
        m.tasks[2].earliestStart={};
        m.dependencies.append({2,3});
        for(auto profile:{SearchProfile::Portfolio,SearchProfile::Legacy}){
            o.profile=profile;
            r=SchedulingEngine::calculate(m,o);
            QVERIFY(r.isComplete());
            QCOMPARE(r.dates[2].start,friday.addSecs(7200));
            QCOMPARE(r.dates[2].finish,r.dates[3].start);
            QVERIFY(r.productiveIntervals.value(2).isEmpty());
            QVERIFY(!r.productiveIntervals.value(3).isEmpty());
            if(profile==SearchProfile::Portfolio)QCOMPARE(r.search.totalFloatMs.size(),3);
        }
    }
    void modeCrewSeed(){
        auto x=crew(1),y=crew(2),z=crew(3);
        x.skills={"A","B"};y.skills={"X"};z.skills={"A"};
        Resource e;e.id=4;e.type=ResourceType::Equipment;
        auto a=task(1,4),b=task(2,4),c=task(3,4);
        a.earliestStart=start.addSecs(180);
        a.crewRequired=c.crewRequired=true;
        a.trade="A";c.trade="B";c.resources={e};
        a.methods[10].name="X";a.methods[10].duration=2;a.methods[10].trade="X";
        a.methods[10].requirements={e.requirement()};
        a.methods[11].name="A";a.selection={ModePolicy::Prefer,11};
        ScheduleModel m{{a,b,c,task(4,4),task(5,1)},{{1,4},{2,3},{3,5,20./480,LagCalendar::Workday}},
                        start,{},QVector<Resource>{x,y,z,e}};
        for(auto &t:m.tasks)t.calendar=CalendarType::Elapsed;
        ScheduleOptions o;
        o.profile=SearchProfile::Portfolio;o.optimizationGoal=OptimizationGoal::Earliest;o.maxCandidates=512;
        auto r=SchedulingEngine::calculate(m,o);
        QVERIFY(r.isComplete() && r.candidates<=512);
        QCOMPARE(r.methods.value(1),11);
        QCOMPARE(r.crewAssignments.value(1),3);
        QCOMPARE(r.objectives.finish,start.addSecs(29*60));
        SchedulingEngine::validate(m,o,r);
        QVERIFY(r.violations.isEmpty());
        o.profile=SearchProfile::Alns;
        QCOMPARE(SchedulingEngine::calculate(m,o).objectives.finish,r.objectives.finish);
        m.tasks[0].selection={ModePolicy::Locked,10};
        QCOMPARE(SchedulingEngine::calculate(m,o).methods.value(1),10);
    }
    void jointOracle(){
        auto one=crew(1),two=crew(2);
        one.skills={"A","B"};two.skills={"A"};
        auto a=task(1,3),b=task(2,2);
        a.crewRequired=b.crewRequired=true;
        a.trade="A";b.trade="B";
        a.methods[1].name="fast";a.methods[1].trade="B";a.methods[1].duration=2;
        a.methods[2].name="slow";
        ScheduleModel m{{a,b,task(3,1),task(4,1),task(5,1)},{{1,3},{2,4},{3,5},{4,5}},start,{},QVector<Resource>{one,two}};
        // Serial fast on crew 1 finishes by 6. All integer start tuples
        // through that bound cover both task orders and simultaneous starts.
        int optimum=6;
        for(int mode:{1,2})for(int team:{1,2}){
            if(team==2 && mode==1)continue;
            int length=mode==1?2:3;
            for(int i=0;i+length<=6;++i)for(int j=0;j+2<=6;++j){
                if(team==1 && i<j+2 && j<i+length)continue;
                for(int k=i+length;k<6;++k)for(int l=j+2;l<6;++l)
                    for(int t=std::max(k,l)+1;t<6;++t)optimum=std::min(optimum,t+1);
            }
        }
        ScheduleOptions o;
        o.profile=SearchProfile::Portfolio;o.optimizationGoal=OptimizationGoal::Earliest;
        const auto r=SchedulingEngine::calculate(m,o);
        QCOMPARE(optimum,5);
        QCOMPARE(r.objectives.finish,start.addSecs(60*optimum));
        QCOMPARE(r.methods.value(1),2);
        QCOMPARE(r.crewAssignments.value(1),2);
    }
    void portfolioCpm(){
        ScheduleOptions o;
        o.optimizationGoal=OptimizationGoal::Earliest;
        ScheduleModel m{{task(1,2),task(2,3),task(3,4)},{{1,3},{2,3}},start};
        for(auto &a:m.tasks)a.calendar=CalendarType::Elapsed;
        const auto old=SchedulingEngine::calculate(m,o);
        o.profile=SearchProfile::Portfolio;
        auto r=SchedulingEngine::calculate(m,o);
        QCOMPARE(r.dates,old.dates);
        QCOMPARE(r.causes,old.causes);
        QCOMPARE(r.search.route,"single_pass");
        QCOMPARE(r.candidates,1);
        QCOMPARE(r.search.processLowerBound,start.addSecs(420));
        QCOMPARE(r.search.totalFloatMs,(QMap<int,qint64>{{1,60000},{2,0},{3,0}}));
        QVERIFY(!checkedSchedule(r).isEmpty());
        m.tasks[0].earliestStart=start.addSecs(180);
        QCOMPARE(SchedulingEngine::calculate(m,o).search.processLowerBound,start.addSecs(540));
        m.tasks[0].noisy=true;
        QCOMPARE(SchedulingEngine::calculate(m,o).search.route,"duration_or_noise");
        m.tasks[0].noisy=false;
        m.tasks[1].previousDates=r.dates[2];
        QCOMPARE(SchedulingEngine::calculate(m,o).search.route,"baseline");
        m.tasks[1].previousDates.reset();
        m.tasks[2].calendar=CalendarType::Working;
        m.projectStart=start.addDays(4);
        m.dependencies[0].lagDays=1;
        m.dependencies[1].lagDays=1;
        m.dependencies[1].calendar=LagCalendar::Workday;
        m.tasks.append(task(4,0));
        m.tasks.last().type=ActivityType::Milestone;
        m.dependencies.append({3,4});
        auto legacy=o;
        legacy.profile=SearchProfile::Legacy;
        r=SchedulingEngine::calculate(m,o);
        QCOMPARE(r.dates,SchedulingEngine::calculate(m,legacy).dates);
        QVERIFY(r.search.totalFloatMs.isEmpty());
        QCOMPARE(r.candidates,1);
        m.tasks.last().eventStatus=EventStatus::Pending;
        QCOMPARE(SchedulingEngine::calculate(m,o).search.route,"facts_or_event");
    }
    void portfolioLimits(){
        ScheduleOptions o;
        o.profile=SearchProfile::Portfolio;
        o.optimizationGoal=OptimizationGoal::Earliest;
        ScheduleModel m{{task(1)},{},start};
        QCOMPARE(SchedulingEngine::calculate(m,o).candidates,1);
        m.tasks.clear();
        QCOMPARE(SchedulingEngine::calculate(m,o).candidates,1);
        m.tasks={task(1),task(2),task(3)};
        m.tasks[0].parentId=m.tasks[1].parentId=3;
        auto r=SchedulingEngine::calculate(m,o);
        QCOMPARE(r.dates[3].finish,start.addSecs(3600));
        m.site.materials={{1,"M","kg",start,1}};
        QCOMPARE(SchedulingEngine::calculate(m,o).search.route,"site");
        std::atomic_bool cancelled=false;
        o.cancelRequested=&cancelled;
        o.progress=[&](const char *,int,int verified){if(verified)cancelled=true;};
        QCOMPARE(SchedulingEngine::calculate(m,o).status,ScheduleStatus::Cancelled);
        cancelled=false;
        o.timeoutMs=10;
        o.progress=[](const char *,int,int verified){if(verified)QTest::qSleep(15);};
        r=SchedulingEngine::calculate(m,o);
        QCOMPARE(r.termination,"timeout");
        QVERIFY(r.isComplete());
    }
    void portfolioOrderAndCrew(){
        ScheduleOptions o;
        o.optimizationGoal=OptimizationGoal::Earliest;
        o.profile=SearchProfile::Portfolio;
        Resource machine;
        machine.id=10;
        machine.type=ResourceType::Equipment;
        auto a=task(1,1),b=task(2,2),c=task(3,10);
        a.calendar=b.calendar=c.calendar=CalendarType::Elapsed;
        a.resources=b.resources={machine};
        ScheduleModel m{{a,b,c},{{2,3}},start};
        o.maxCandidates=1;
        QCOMPARE(SchedulingEngine::calculate(m,o).objectives.finish,start.addSecs(780));
        o.maxCandidates=32;
        auto r=SchedulingEngine::calculate(m,o);
        QCOMPARE(r.objectives.finish,start.addSecs(720));
        QCOMPARE(r.search.readyRule,"tail");
        QCOMPARE(r.search.processLowerBound,r.objectives.finish);
        QVERIFY(r.search.totalFloatMs.isEmpty());
        QVERIFY(r.dates[2].finish<=r.dates[1].start);
        auto x=crew(1),y=crew(2);
        x.skills.append("B");
        a=task(1,2);b=task(2,2);
        a.crewRequired=b.crewRequired=true;
        b.trade="B";
        m={{a,b},{},start,{},QVector<Resource>{x,y}};
        o.maxCandidates=1;
        QCOMPARE(SchedulingEngine::calculate(m,o).objectives.finish,start.addSecs(240));
        o.maxCandidates=3;
        r=SchedulingEngine::calculate(m,o);
        QCOMPARE(r.objectives.finish,start.addSecs(120));
        QCOMPARE(r.crewAssignments.value(1),2);
        QCOMPARE(r.crewAssignments.value(2),1);
        // Only B also needs the short-lived permit.
        auto gate=task(3,0);
        gate.type=ActivityType::Milestone;
        gate.eventStatus=EventStatus::Planned;
        gate.eventTime=start.addSecs(120);
        auto permit=machine;
        permit.id=11;
        permit.deactivationEventId=3;
        a=task(1,2);b=task(2,2);
        a.resources={machine};b.resources={machine,permit};
        m={{a,b,gate},{},start};
        o.maxCandidates=32;
        r=SchedulingEngine::calculate(m,o);
        QVERIFY(r.isComplete());
        QCOMPARE(r.dates[2].finish,gate.eventTime);
        QVERIFY(!r.occupancy[2][11].isEmpty());
        QCOMPARE(r.occupancy[2][11].last().finish,gate.eventTime);
        QCOMPARE(r.dates[1].finish,start.addSecs(240));
    }
    void alnsIntegerOracle(){
        // Two continuous identical crews, no releases or precedence. For any
        // assignment, packing each crew from zero is optimal by the load bound.
        std::mt19937 rng(20261220);
        ScheduleOptions o;
        o.optimizationGoal=OptimizationGoal::Earliest;
        o.maxCandidates=128;
        int hits=0,improvements=0;
        for(int sample=0;sample<100;++sample){
            ScheduleModel m{{},{},start,{},QVector<Resource>{crew(1),crew(2)}};
            for(int i=1;i<=5;++i){
                auto a=task(i,1+int(rng()%9));
                a.calendar=CalendarType::Elapsed;
                a.crewRequired=true;
                m.tasks.append(a);
            }
            auto &a=m.tasks.first();
            a.methods[1].name="normal";
            a.methods[2].name="alternate";
            int alternate=1+int(rng()%9);
            a.methods[2].duration=alternate;
            if(sample%3==0)a.selection={ModePolicy::Locked,1};
            int optimum=46;
            for(int mode:{1,2})for(int mask=0;mask<32;++mask){
                if(mode==2 && sample%3==0)continue;
                int load[2]={};
                for(int i=0;i<5;++i)
                    load[(mask>>i)&1]+=(!i && mode==2)?alternate:m.tasks[i].durationMinutes;
                optimum=std::min(optimum,std::max(load[0],load[1]));
            }
            o.profile=SearchProfile::Portfolio;
            const auto baseline=SchedulingEngine::calculate(m,o);
            o.profile=SearchProfile::Alns;
            o.searchSeed=sample;
            auto result=SchedulingEngine::calculate(m,o);
            SchedulingEngine::validate(m,o,result);
            QVERIFY(result.isComplete() && result.violations.isEmpty());
            QVERIFY(!engine::better(baseline,result,o.optimizationGoal));
            if(result.objectives.finish<baseline.objectives.finish)++improvements;
            auto seconds=start.secsTo(result.objectives.finish);
            QVERIFY(seconds>=60*optimum);
            if(seconds==60*optimum)++hits;
        }
        qInfo()<<"ALNS integer oracle matches"<<hits<<"/ 100";
        QCOMPARE(hits,100);
        QVERIFY(improvements>0);
    }
    void alnsSkilledOracle(){
        // Five elapsed jobs, a zero-time join and integer unit ticks. Any
        // feasible mode admits a serial topological schedule within 9 ticks.
        // Place jobs in index order but enumerate ALL starts (including earlier
        // starts than already placed independent jobs) and skilled crews.
        auto one=crew(1),two=crew(2),three=crew(3);
        one.skills={"A"};two.skills={"B"};three.skills={"A","B"};
        Resource lift;
        lift.id=4;lift.type=ResourceType::Equipment;lift.capacity=2;
        for(int variant:{0,1,2}){
            ScheduleModel model{{},{{1,6},{2,6},{6,4},{6,5}},start,{},QVector<Resource>{one,two,three,lift}};
            for(int i=1;i<=5;++i){
                auto a=task(i,i<=2?2:i==3?3:1);
                a.crewRequired=true;
                a.trade=i==2 || i==5?"B":"A";
                a.calendar=CalendarType::Elapsed;
                auto demand=lift.requirement();
                if(i==3 && variant==2)demand.demand=3;
                a.requirements={demand};
                model.tasks.append(a);
            }
            auto &choice=model.tasks[2];
            choice.methods[1].name="long";
            choice.methods[2].name="short";
            choice.methods[2].duration=1;
            if(variant)choice.selection={ModePolicy::Locked,1};
            auto join=task(6,0);
            join.type=ActivityType::Milestone;
            join.calendar=CalendarType::Elapsed;
            model.tasks.append(join);
            int optimum=10;
            for(int mode:{1,2}){
                if(variant && mode!=1)continue;
                int duration[]={2,2,mode==1?3:1,1,1};
                int end[5]={},usage[9]={};
                bool busy[3][9]={};
                auto visit=[&](auto &&self,int job,int span)->void{
                    if(job==5){optimum=std::min(optimum,span);return;}
                    const int low=job>=3?std::max(end[0],end[1]):0;
                    int units=job==2 && variant==2?3:1;
                    for(int team:{job==1 || job==4?1:0,2}){
                        for(int t=low;t+duration[job]<optimum;++t){
                            end[job]=t+duration[job];
                            bool fits=true;
                            for(int j=t;j<end[job];++j)
                                if(usage[j]+units>2 || busy[team][j])fits=false;
                            if(!fits)continue;
                            for(int j=t;j<end[job];++j){usage[j]+=units;busy[team][j]=true;}
                            self(self,job+1,std::max(span,end[job]));
                            for(int j=t;j<end[job];++j){usage[j]-=units;busy[team][j]=false;}
                        }
                    }
                };
                visit(visit,0,0);
            }
            QCOMPARE(optimum,variant==0?4:variant==1?5:10);
            for(auto profile:{SearchProfile::Portfolio,SearchProfile::Alns}){
                ScheduleOptions o;
                o.optimizationGoal=OptimizationGoal::Earliest;
                o.profile=profile;
                o.maxCandidates=128;
                auto result=SchedulingEngine::calculate(model,o);
                SchedulingEngine::validate(model,o,result);
                QVERIFY(result.violations.isEmpty());
                if(optimum==10){
                    QCOMPARE(result.status,ScheduleStatus::Infeasible);
                    QVERIFY(result.impossible.contains(3));
                }else{
                    QVERIFY(result.isComplete());
                    QCOMPARE(result.objectives.finish,start.addSecs(60*optimum));
                    QCOMPARE(result.dates[6].start,result.dates[6].finish);
                    QCOMPARE(result.dates[6].finish,std::max(result.dates[1].finish,result.dates[2].finish));
                    if(variant)QCOMPARE(result.methods.value(3),1);
                }
            }
        }
    }
    void alnsPhases(){
        ScheduleOptions o;
        o.profile=SearchProfile::Alns;
        Resource crane;
        crane.id=4;crane.type=ResourceType::Equipment;
        auto a=task(1,120),b=task(2,120);
        a.resources={crane};
        crane.phaseMinutes=30;
        for(auto phase:{OccupancyMode::StartPhase,OccupancyMode::FinishPhase}){
            crane.occupancy=phase;
            b.resources={crane};
            ScheduleModel m{{a,b},{},start};
            o.resourceLevelingMode=ResourceLevelingMode::Delay;
            auto r=SchedulingEngine::calculate(m,o);
            QVERIFY(r.isComplete());
            const auto span=r.occupancy[2][4].first();
            QCOMPARE(span.start.secsTo(span.finish),1800);
            QVERIFY(span.finish<=r.dates[1].start || span.start>=r.dates[1].finish);
            o.resourceLevelingMode=ResourceLevelingMode::AllowOverload;
            auto diagnostic=SchedulingEngine::calculate(m,o);
            QCOMPARE(diagnostic.status,ScheduleStatus::Diagnostic);
            QVERIFY(diagnostic.search.operators.isEmpty());
        }
    }
    void alnsLocality(){
        Resource machine;
        machine.id=10;machine.type=ResourceType::Equipment;
        for(bool grouped:{false,true}){
            ScheduleOptions o;
            o.optimizationGoal=grouped?OptimizationGoal::Continuity:OptimizationGoal::Earliest;
            o.profile=SearchProfile::Portfolio;
            ScheduleModel m{{},{},start,{},QVector<Resource>{machine,crew(1),crew(2)}};
            for(int id=1;id<=10;++id){
                auto a=task(id,10);
                a.priority=id;
                a.requirements={machine.requirement()};
                if(grouped){
                    a.crewRequired=true;
                    a.parentId=20+id%2;
                }
                m.tasks.append(a);
            }
            if(grouped){
                m.tasks<<task(20)<<task(21);
                m.dependencies={{10,8},{8,6},{3,1}};
                auto &a=m.tasks[9];
                a.methods[1].name="locked";
                a.methods[2].name="alternate";
                a.selection={ModePolicy::Locked,1};
            }
            auto initial=SchedulingEngine::calculate(m,o);
            QVERIFY(initial.isComplete());
            auto normalized=SchedulingEngine::normalize(m,o);
            QMap<int,QVector<int>> choices;
            QMap<int,int> ids;
            if(grouped){
                choices[10]={1};
                ids[10]=1;
                auto &a=normalized.tasks[9];
                a=effectiveActivity(a,1,{{10,machine}});
            }
            engine::Compiled graph(normalized);
            engine::ReplaySeed seed{{},{},grouped,normalized.dependencies};
            auto base=engine::serial(graph,seed.links,o,grouped,{},&seed.order);
            SchedulingEngine::validate(normalized,o,base);
            QVERIFY(base.isComplete());
            if(!grouped)QCOMPARE(seed.order,QVector<int>({10,9,8,7,6,5,4,3,2,1}));
            engine::Neighborhoods moves(graph,choices,42);
            auto proposal=moves.propose("random",0,base,seed,ids);
            QCOMPARE(proposal.moved,QVector<int>{3});
            QVector<int> decoded;
            auto result=engine::serial(graph,seed.links,o,seed.grouped,proposal,&decoded);
            SchedulingEngine::validate(normalized,o,result);
            QVERIFY(result.isComplete());
            if(!grouped)QVERIFY(decoded.indexOf(3)!=seed.order.indexOf(3));
            decoded.removeOne(3);
            seed.order.removeOne(3);
            QCOMPARE(decoded,seed.order);
            o.profile=SearchProfile::Alns;
            o.maxCandidates=128;
            auto deep=SchedulingEngine::calculate(m,o);
            QVERIFY(deep.isComplete());
            if(grouped)QCOMPARE(deep.methods.value(10),1);
            QVERIFY(!engine::better(initial,deep,o.optimizationGoal));
        }
    }
    void alnsReplay(){
        ScheduleOptions o;
        o.maxCandidates=128;
        o.profile=SearchProfile::Portfolio;
        ScheduleModel m{{},{},start,{},QVector<Resource>{crew(1),crew(2)}};
        for(int i=1;i<=10;++i){
            auto a=task(i,15*i);
            a.crewRequired=true;
            a.methods[2*i].name="normal";
            a.methods[2*i+1].name="alternative";
            a.methods[2*i+1].duration=10*(11-i);
            if(i==1)a.selection={ModePolicy::Locked,2};
            if(i>5)m.dependencies.append({i-5,i});
            m.tasks.append(a);
        }
        const auto initial=SchedulingEngine::calculate(m,o);
        QVERIFY(initial.isComplete());
        o.profile=SearchProfile::Alns;
        o.searchSeed=17;
        auto result=SchedulingEngine::calculate(m,o);
        QVERIFY(result.isComplete());
        QCOMPARE(result.methods.value(1),2);
        QVERIFY(!engine::better(initial,result,o.optimizationGoal));
        QCOMPARE(result.search.operators.size(),5);
        QVERIFY(!checkedSchedule(result).isEmpty());
        QCOMPARE(result.candidates,128);
        QCOMPARE(result.verified,result.candidates);
        QCOMPARE(result.search.valid,result.verified);
        SchedulingEngine::validate(m,o,result);
        QVERIFY(result.violations.isEmpty());
        std::atomic_bool cancel=false;
        o.cancelRequested=&cancel;
        o.progress=[&](const char *,int n,int){if(n>initial.candidates+2)cancel=true;};
        QCOMPARE(SchedulingEngine::calculate(m,o).status,ScheduleStatus::Cancelled);
        cancel=false;
        o.progress={};
        auto repeat=SchedulingEngine::calculate(m,o);
        QCOMPARE(result.dates,repeat.dates);
        QCOMPARE(result.methods,repeat.methods);
        QCOMPARE(result.crewAssignments,repeat.crewAssignments);
        QVERIFY(result.search.operators==repeat.search.operators);
        o.stagnationLimit=0;
        auto stopped=SchedulingEngine::calculate(m,o);
        QCOMPARE(stopped.termination,"stagnation");
        QCOMPARE(stopped.dates,initial.dates);
        QCOMPARE(stopped.methods,initial.methods);
        o.stagnationLimit=128;
        o.timeoutMs=100;
        o.progress=[&](const char *phase,int,int verified){
            if(verified==initial.verified+1 && qstrcmp(phase,"verified")==0)QTest::qSleep(110);
        };
        const auto timed=SchedulingEngine::calculate(m,o);
        QCOMPARE(timed.termination,"timeout");
        QVERIFY(timed.isComplete());
        QVERIFY(!engine::better(initial,timed,o.optimizationGoal));
        o.timeoutMs=0;
        o.progress={};
        auto afterTimeout=SchedulingEngine::calculate(m,o);
        QCOMPARE(afterTimeout.dates,repeat.dates);
        QCOMPARE(afterTimeout.methods,repeat.methods);
        QCOMPARE(afterTimeout.crewAssignments,repeat.crewAssignments);
    }
    void portfolioModes(){
        ScheduleOptions o;
        o.optimizationGoal=OptimizationGoal::Earliest;
        o.profile=SearchProfile::Portfolio;
        Resource machine;
        machine.id=1;machine.type=ResourceType::Equipment;
        ScheduleModel m{{},{},start,{},QVector<Resource>{machine}};
        for(int i=1;i<=2;++i){
            auto a=task(i,4);
            a.calendar=CalendarType::Elapsed;
            a.methods[2*i].name="fast";
            a.methods[2*i].requirements={machine.requirement()};
            a.methods[2*i+1].name="slow";
            a.methods[2*i+1].duration=6;
            a.selection={ModePolicy::Prefer,2*i};
            m.tasks.append(a);
        }
        auto r=SchedulingEngine::calculate(m,o);
        QCOMPARE(r.objectives.finish,start.addSecs(360));
        QCOMPARE(r.preferences,1);
        QCOMPARE(r.combinations,4);
        QCOMPARE(r.search.processLowerBound,start.addSecs(240));
        QVERIFY(r.search.totalFloatMs.isEmpty());
        for(auto &a:m.tasks)a.selection.policy=ModePolicy::Locked;
        QCOMPARE(SchedulingEngine::calculate(m,o).objectives.finish,start.addSecs(480));
        // Two independent critical chains. Neither single switch improves
        // makespan. Exhaust all integer starts up to the known feasible bound.
        for(auto &a:m.tasks){
            a.selection.policy=ModePolicy::Prefer;
            a.methods[2*a.id].requirements.clear();
            a.methods[2*a.id+1].duration=2;
        }
        m.tasks<<task(3,1)<<task(4,1)<<task(5,1);
        m.dependencies={{1,3},{2,4},{3,5},{4,5}};
        int optimum=6;
        for(int x:{4,2})for(int y:{4,2})
            for(int a=0;a+x<=6;++a)for(int b=0;b+y<=6;++b)
                for(int c=a+x;c<6;++c)for(int d=b+y;d<6;++d)
                    for(int e=std::max(c,d)+1;e<6;++e)optimum=std::min(optimum,e+1);
        r=SchedulingEngine::calculate(m,o);
        QCOMPARE(r.objectives.finish,start.addSecs(60*optimum));
        QCOMPARE(r.preferences,0);
        m.tasks.clear();m.dependencies.clear();
        for(int i=1;i<=20;++i){
            auto a=task(i);
            for(int k=0;k<3;++k){
                auto &v=a.methods[i*3+k];
                v.name=QString::number(k);v.duration=5-k;
            }
            m.tasks.append(a);
        }
        r=SchedulingEngine::calculate(m,o);
        QVERIFY(r.isComplete());
        QCOMPARE(r.candidates,32);
        for(int i=0;i<4;++i)QCOMPARE(SchedulingEngine::calculate(m,o).methods,r.methods);
        o.maxCandidates=128;
        QVERIFY(!engine::better(r,SchedulingEngine::calculate(m,o),o.optimizationGoal));
    }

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
    void invalidArchiveReferences(){
        ScheduleResult r;
        r.causes[1].append({"CAPACITY",1,{2},{start,start.addSecs(60)}});
        auto wire=checkedSchedule(r);
        auto payload=wire.mid(32);
        // The final v3 field is the last dictionary index. Keep the outer
        // checksum valid to exercise the independent reference bounds check.
        payload[payload.size()-1]=1;
        auto invalid=QCryptographicHash::hash(payload,QCryptographicHash::Sha256)+payload;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,decodeSchedule(invalid));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,decodeSchedule(QByteArray(maxScheduleBytes+1,Qt::Uninitialized)));
    }
    void validationInterruption(){
        Resource resource;resource.id=1;resource.type=ResourceType::Equipment;resource.capacity=2;
        auto a=task(1);a.resources={resource};
        a.execution.status=ExecutionStatus::Completed;
        a.execution.actualStart=start;
        a.execution.actualFinish=start.addSecs(2048);
        for(int i=0;i<2048;++i)a.execution.actualOccupancy[1].append({start.addSecs(i),start.addSecs(i+1)});
        auto b=a;b.id=2;
        ScheduleModel m{{a,b,task(3)},{},start};
        ScheduleOptions options;options.optimizationGoal=OptimizationGoal::Earliest;
        std::atomic_bool stop=false;
        options.cancelRequested=&stop;
        engine::Profile profile;
        QScopedValueRollback guard(engine::profile,&profile);
        int ticks=0;
        profile.capacityValidationCheckpoint=[&]{if(++ticks==20)stop=true;};
        auto r=SchedulingEngine::calculate(m,options);
        QCOMPARE(r.status,ScheduleStatus::Cancelled);
        QVERIFY(!r.publishable() && r.dates.isEmpty());
        stop=false;
        profile.capacityValidationCheckpoint={};
        QVERIFY(SchedulingEngine::calculate(m,options).isComplete());
        for(int target:{1,2}){
            options.timeoutMs=200;
            int candidate=0;
            options.progress=[&](const char *phase,int count,int){
                if(qstrcmp(phase,"candidate")==0){candidate=count;ticks=0;}
            };
            profile.capacityValidationCheckpoint=[&]{
                if(candidate==target && ++ticks==20)QThread::msleep(210);
            };
            auto timed=SchedulingEngine::calculate(m,options);
            QCOMPARE(timed.termination,"timeout");
            QCOMPARE(timed.verified,target-1);
            QCOMPARE(timed.publishable(),target==2);
            if(target==2)QCOMPARE(timed.actuals.value(1),a.execution);
            else QCOMPARE(timed.status,ScheduleStatus::Invalid);
        }
    }
    void capacityOracle(){
        std::mt19937 rng(20261220);
        auto time=[&](int i){return start.addSecs(i*900);};
        // Frozen endpoint scan. Actual and forecast rows share Allocation.
        auto reference=[](const QVector<Allocation> &rows,Span window,double demand,double cap){
            QVector<Allocation> overlaps;
            if(window.finish<=window.start || demand<=0)return overlaps;
            QSet<QDateTime> points{window.start,window.finish};
            // Tolerance covers only binary rounding of the compared values so
            // a zero limit cannot absorb a tiny positive demand.
            auto exceeds=[](double total,double limit){
                return total-limit>16*std::numeric_limits<double>::epsilon()*std::max(total,limit);
            };
            // Empty intervals never consume capacity, even for one row.
            for(const auto &a:rows)if(a.start<a.finish && a.start<window.finish && window.start<a.finish){
                overlaps.append(a);
                points.insert(std::max(a.start,window.start));
                points.insert(std::min(a.finish,window.finish));
            }
            if(overlaps.size()==1)return exceeds(overlaps.first().demand+demand,cap)?overlaps:QVector<Allocation>{};
            auto sorted=points.values();
            std::sort(sorted.begin(),sorted.end());
            for(int i=1;i<sorted.size();++i){
                QVector<Allocation> active;
                double total=demand;
                for(const auto &a:overlaps)if(a.start<sorted[i] && sorted[i-1]<a.finish){
                    total+=a.demand;active.append(a);
                }
                if(exceeds(total,cap))return active;
            }
            return QVector<Allocation>{};
        };
        for(int trial=0;trial<10000;++trial){
            QVector<Allocation> rows;
            int count=int(rng()%24);
            for(int id=1;id<=count;++id){
                int from=int(rng()%12);
                rows.append({time(from),time(from+int(rng()%9)),(1+rng()%10)/10.,id});
            }
            int from=int(rng()%8);
            Span window{time(from),time(from+int(rng()%12))};
            double demand=(rng()%10)/10.,cap=1+int(rng()%5)-(trial%3==0?1e-9:0);
            auto expected=reference(rows,window,demand,cap);
            auto actual=capacityBlockers(rows,window,demand,cap);
            QCOMPARE(actual.size(),expected.size());
            for(int i=0;i<actual.size();++i){
                QCOMPARE(actual[i].taskId,expected[i].taskId);
                QCOMPARE(actual[i].demand,expected[i].demand);
                QCOMPARE(actual[i].finish,expected[i].finish);
            }
        }
    }
    void capacityBoundaries(){
        auto mid=start.addSecs(600),end=start.addSecs(1800);
        Span query{start,end};
        QVERIFY(capacityBlockers({{mid,mid,1,7}},query,1,1).isEmpty());
        QVector<Allocation> parts{{mid,end,.4,9},{start,mid,.5,3},{mid,end,.1,1}};
        // Only rounding-scale noise (a few ulps) is absorbed; a 5e-10 real overload is rejected.
        QVERIFY(capacityBlockers(parts,query,.5+5e-16,1).isEmpty());
        QVERIFY(!capacityBlockers(parts,query,.5+5e-10,1).isEmpty());
        parts[1].demand=.1;
        auto blockers=capacityBlockers(parts,query,.5+2e-9,1);
        QCOMPARE(blockers.size(),2);
        QCOMPARE(blockers[0].taskId,9);
        QCOMPARE(blockers[1].taskId,1);
        for(int k:{1024,2048,4096}){
            QVector<Allocation> rows;
            for(int i=0;i<k;++i)rows.append({start.addSecs(i),start.addSecs(i+1),1,i+1});
            WorkCalendar calendar;
            int polls=0;
            calendar.checkpoint=[&](QDate){++polls;};
            QVERIFY(capacityBlockers(rows,{start,start.addSecs(k)},1,2,&calendar).isEmpty());
            QVERIFY(polls>0 && polls<=k/16);
            for(auto &r:rows)r.demand=.75;
            polls=0;
            QVERIFY(capacityBlockers(rows,{start,start.addSecs(k)},.25,1,&calendar).isEmpty());
            QVERIFY(polls<=2*k);
        }
    }
    void dailyCapacityJump(){
        auto a=task(3,60);
        Resource r;r.id=1;r.capacity=4;r.dailyCapacity[start.date()]=2;
        const auto half=start.addSecs(1800),end=start.addSecs(3600);
        Allocations loads{{1,{{start,half,0.75,1},{start,end,0.75,2},{half,end,0.25,4}}}};
        auto slot=earliestResourceSlot({},a,start,{r},loads,{});
        QVERIFY(!slot.conflicts.isEmpty());
        QCOMPARE(slot.conflicts.first().blockers,QVector<int>({1,2}));
        QCOMPARE(slot.conflicts.first().releaseAt,half);
        QCOMPARE(slot.dates.start,half);
        r.dailyCapacity.clear();
        QCOMPARE(earliestResourceSlot({},a,start,{r},loads,{}).dates.start,start);
    }
    void mixedActualForecast(){
        Resource machine;machine.id=4;machine.type=ResourceType::Equipment;machine.capacity=2;
        auto fact=task(1),first=task(2),next=task(3);
        fact.resources=first.resources=next.resources={machine};
        fact.execution.status=ExecutionStatus::Completed;
        fact.execution.actualStart=start;
        fact.execution.actualFinish=start.addSecs(1800);
        fact.execution.actualOccupancy[4]={{start,fact.execution.actualFinish}};
        ScheduleModel m{{fact,first,next},{},start};
        auto result=SchedulingEngine::calculate(m);
        QVERIFY(result.isComplete());
        QCOMPARE(result.dates[2].start,start);
        QCOMPARE(result.dates[3].start,fact.execution.actualFinish);
        ScheduleOptions o;
        o.profile=SearchProfile::Alns;
        auto deep=SchedulingEngine::calculate(m,o);
        QVERIFY(deep.isComplete());
        QCOMPARE(deep.dates[1],result.dates[1]);
        QCOMPARE(deep.occupancy[1],result.occupancy[1]);
        QVERIFY(std::any_of(result.causes[3].cbegin(),result.causes[3].cend(),[](const auto &cause){
            return cause.code=="CAPACITY" && cause.blockers==QVector<int>({1,2});
        }));
    }
    void groupedReadyOrder(){
        auto a=task(1),b=task(2),c=task(3);
        a.parentId=c.parentId=10;b.parentId=11;
        a.crewRequired=b.crewRequired=c.crewRequired=true;
        ScheduleModel model{{a,b,c,task(10),task(11)},{},start,{},QVector<Resource>{crew(1)}};
        ScheduleOptions options;options.maxCandidates=1;
        options.optimizationGoal=OptimizationGoal::Continuity;
        auto dynamic=SchedulingEngine::calculate(model,options);
        QVERIFY(dynamic.isComplete());
        QCOMPARE(dynamic.dates[3].start,dynamic.dates[1].finish);
        options.optimizationGoal=OptimizationGoal::Earliest;
        auto fixed=SchedulingEngine::calculate(model,options);
        QVERIFY(fixed.isComplete());
        QCOMPARE(fixed.dates[2].start,fixed.dates[1].finish);
        model.tasks[2].previousDates=Span{start,start.addSecs(3600)};
        options.optimizationGoal=OptimizationGoal::Stable;
        auto stable=SchedulingEngine::calculate(model,options);
        QVERIFY(stable.isComplete());
        QCOMPARE(stable.search.strategy,OptimizationGoal::Stable);
    }
    void releaseRollback(){
        auto owner=task(1),consumer=task(2),gate=task(3,0);
        Resource r;r.id=4;r.type=ResourceType::Equipment;
        consumer.resources={r};
        r.occupancy=OccupancyMode::UntilReleaseEvent;r.releaseEventId=3;
        owner.resources={r};
        owner.methods[1].name="a";owner.methods[2].name="b";
        gate.type=ActivityType::Milestone;
        ScheduleModel m{{owner,consumer,gate},{{1,2},{2,3}},start};
        ScheduleOptions o;o.maxCandidates=1;
        auto first=SchedulingEngine::calculate(m,o);
        QCOMPARE(first.termination,"candidate_limit");
        QCOMPARE(first.verified,0);
        QVERIFY(!first.publishable());
        auto full=SchedulingEngine::calculate(m);
        QCOMPARE(full.status,ScheduleStatus::Partial);
        QVERIFY(full.candidates>full.verified);
        QVERIFY(full.occupancy.isEmpty());
        QCOMPARE(SchedulingEngine::calculate(m).pendingTaskIds,full.pendingTaskIds);
    }
    void sharedBudget(){
        auto a=task(1);
        a.methods[1].name="first";a.methods[2].name="second";
        ScheduleModel m{{a},{},start};
        ScheduleOptions o;
        o.maxCandidates=1;
        const auto one=SchedulingEngine::calculate(m,o);
        QVERIFY(one.isComplete());
        QCOMPARE(one.search.valid,1);
        QCOMPARE(one.termination,"candidate_limit");
        o.maxCandidates=32;o.maxIterations=one.search.iterations;
        auto limited=SchedulingEngine::calculate(m,o);
        QCOMPARE(limited.termination,"iteration_limit");
        QCOMPARE(limited.methods,one.methods);
        QVERIFY(limited.isComplete());
        o.maxIterations=100000;
        for(auto stage:{"candidate","verified"}){
            o.timeoutMs=50;
            o.progress=[stage](const char *at,int,int){if(qstrcmp(stage,at)==0)QThread::msleep(60);};
            auto timed=SchedulingEngine::calculate(m,o);
            QCOMPARE(timed.termination,"timeout");
            QCOMPARE(timed.isComplete(),qstrcmp(stage,"verified")==0);
            if(timed.isComplete())QCOMPARE(timed.methods,one.methods);
            else QCOMPARE(timed.status,ScheduleStatus::Invalid);
        }
        std::atomic_bool stop=false;
        o.timeoutMs=0;o.cancelRequested=&stop;
        o.progress=[&](const char *at,int,int){if(qstrcmp(at,"verified")==0)stop=true;};
        auto cancelled=SchedulingEngine::calculate(m,o);
        QCOMPARE(cancelled.status,ScheduleStatus::Cancelled);
        QVERIFY(cancelled.dates.isEmpty());
        QVERIFY(SchedulingEngine::calculate(m).isComplete());
    }
    void actualModeCapacityProof(){
        Resource r;r.id=1;r.type=ResourceType::Equipment;r.demand=2;
        auto a=task(1);
        a.methods[1].name="fixed";a.methods[1].requirements={r.requirement()};
        a.methods[2].name="free";
        a.actualMethod=1;a.execution.status=ExecutionStatus::InProgress;
        a.execution.actualStart=start;a.execution.remainingDurationMinutes=30;
        ScheduleOptions o;o.statusDate=start.date().addDays(1);o.historyBytes=0;
        ScheduleModel m{{a},{},start,{},QVector<Resource>{r}};
        auto result=SchedulingEngine::calculate(m,o);
        QCOMPARE(result.status,ScheduleStatus::Infeasible);
        QVERIFY(result.search.droppedConflicts>0);
        QVERIFY(result.search.attempts.isEmpty());
        QVERIFY(!result.conflicts.isEmpty());
        QCOMPARE(result.actualMethods.value(1),1);
        o.profile=SearchProfile::Portfolio;
        auto enhanced=SchedulingEngine::calculate(m,o);
        QCOMPARE(enhanced.actualMethods.value(1),1);
        QCOMPARE(enhanced.status,ScheduleStatus::Infeasible);
        o.profile=SearchProfile::Alns;
        auto deep=SchedulingEngine::calculate(m,o);
        QCOMPARE(deep.status,ScheduleStatus::Infeasible);
        QCOMPARE(deep.actualMethods.value(1),1);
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

    void inventoryOverflowDiagnostics(){
        auto a=task(1),b=task(2);
        ScheduleModel model{{a,b},{},start};
        Material material;material.id=1;material.name="砂";material.unit="t";material.openingAt=start;material.openingStock=0;
        model.site.materials={material};
        auto demand=[&](int taskId,double quantity){
            StockEntry e;e.materialId=1;e.kind=StockKind::Demand;e.quantity=quantity;e.unit="t";e.taskId=taskId;return e;
        };
        model.site.stock={demand(1,1e308),demand(2,1e308)};
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,SchedulingEngine::normalize(model,{}));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,validateStock(model,{}));
        // Two receipts or a negative opening combined with large deliveries are rejected too.
        model.site.stock={demand(1,10),demand(2,10)};
        StockEntry received;received.materialId=1;received.kind=StockKind::Received;received.quantity=1e308;received.unit="t";received.time=start;
        model.site.stock.append(received);model.site.stock.append(received);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,validateStock(model,{}));
        model.site.stock={demand(1,1),demand(2,1)};
        model.site.materials[0].openingStock=-1e308;
        model.site.stock.append(received);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,validateStock(model,{}));
        // Large but safely representable quantities remain valid.
        model.site.materials[0].openingStock=1e300;
        model.site.stock={demand(1,1e299),demand(2,1e299)};
        auto large=SchedulingEngine::calculate(model);
        QVERIFY(large.isComplete());
        QVERIFY(large.reservations[1][1]>0);
        // Runtime accumulated overflow in a result must not be published.
        model.site.materials[0].openingStock=10;
        model.site.stock={demand(1,1),demand(2,1)};
        auto result=SchedulingEngine::calculate(model);
        QVERIFY(result.isComplete());
        result.reservations[1][1]=1e308;
        result.reservations[2][1]=1e308;
        SchedulingEngine::validate(model,{},result);
        QCOMPARE(result.status,ScheduleStatus::Invalid);
        QVERIFY(!result.publishable());
        QVERIFY(std::any_of(result.hardIssues[0].cbegin(),result.hardIssues[0].cend(),
            [](const ScheduleConflict &c){return c.code=="NUMERIC_OVERFLOW" && c.materialId==1;}));
        auto nonfinite=SchedulingEngine::calculate(model);
        nonfinite.reservations[1][1]=std::numeric_limits<double>::quiet_NaN();
        SchedulingEngine::validate(model,{},nonfinite);
        QCOMPARE(nonfinite.status,ScheduleStatus::Invalid);
        QVERIFY(!nonfinite.publishable());
        QVERIFY(std::any_of(nonfinite.hardIssues[1].cbegin(),nonfinite.hardIssues[1].cend(),
            [](const ScheduleConflict &c){return c.code=="NUMERIC_OVERFLOW";}));
    }
    void openHoldHonorsTemporaryDailyCapacity(){
        Resource equipment;equipment.id=7;equipment.name="汽车吊";equipment.type=ResourceType::Equipment;equipment.capacity=1;
        equipment.dailyCapacity[start.date()]=2;
        auto held=equipment;held.occupancy=OccupancyMode::UntilReleaseEvent;held.releaseEventId=3;
        Activity a=task(1,60);a.resources={held};
        Activity b=task(2,360);b.resources={equipment};
        Activity release=task(3,0);release.type=ActivityType::Milestone;
        ScheduleModel m{{a,b,release},{{1,2},{2,3}},start,{},QVector<Resource>{equipment}};
        auto result=SchedulingEngine::calculate(m);
        QVERIFY2(result.isComplete(),qPrintable(result.reasons.value(2)));
        QCOMPARE(result.dates[1].start,start);
        QCOMPARE(result.dates[2].start,start.addSecs(3600));
        QCOMPARE(result.dates[2].finish,civil(start.date(),QTime(16,0)));
        QCOMPARE(result.dates[3].finish,result.dates[2].finish);
        QCOMPARE(result.occupancy[1][7].size(),1);
        QCOMPARE(result.occupancy[1][7].first().finish,result.dates[3].finish);
        SchedulingEngine::validate(m,{},result);
        QVERIFY2(result.violations.isEmpty(),qPrintable(result.violations.value(0).join(";")));
        // Without the temporary capacity increase the unresolved hold stays conservative.
        Resource plain=equipment;plain.dailyCapacity.clear();
        auto heldPlain=plain;heldPlain.occupancy=OccupancyMode::UntilReleaseEvent;heldPlain.releaseEventId=3;
        Activity tightA=task(1,60);tightA.resources={heldPlain};
        Activity tightB=task(2,360);tightB.resources={plain};
        ScheduleModel tight{{tightA,tightB,release},{{1,2},{2,3}},start,{},QVector<Resource>{plain}};
        auto partial=SchedulingEngine::calculate(tight);
        QCOMPARE(partial.status,ScheduleStatus::Partial);
        QVERIFY(partial.pendingTaskIds.contains(2));
        QVERIFY(partial.pendingTaskIds.contains(1));
        QVERIFY(partial.reasons.value(1).contains("释放事件未解析"));
        QVERIFY(partial.dates.isEmpty());
        // A bounded hold still blocks work across the day capacity drops back to 1.
        WorkCalendar calendar;
        Resource crane;crane.id=8;crane.type=ResourceType::Equipment;crane.capacity=1;crane.dailyCapacity[start.date()]=2;
        Allocations allocations;
        allocations[8].append({start,civil(start.date().addDays(1),QTime(10,0)),1,90});
        Activity next=task(4,600);next.resources={crane};
        auto slot=earliestResourceSlot(calendar,next,start,{crane},allocations,{});
        QCOMPARE(slot.dates.start,civil(start.date().addDays(1),QTime(10,0)));
        QCOMPARE(slot.dates.finish,civil(start.date().addDays(2),QTime(12,0)));
        // An open hold can use a capacity-2 day, but not a following normal day.
        Allocations open;open[8].append({start,openHoldEnd(),1,91,{},true});
        Activity oneDay=task(5,480);oneDay.resources={crane};
        auto fits=earliestResourceSlot(calendar,oneDay,start,{crane},open,{});
        QVERIFY(!fits.unavailable);
        QCOMPARE(fits.dates.start,start);
        QCOMPARE(fits.dates.finish,civil(start.date(),QTime(17,0)));
        Activity twoDays=task(6,960);twoDays.resources={crane};
        auto blocked=earliestResourceSlot(calendar,twoDays,start,{crane},open,{});
        QVERIFY(!blocked.capacityExceeded.isEmpty());
    }
    void sameInstantSpaceFactConflicts(){
        Resource face;face.id=2;face.name="作业面";face.type=ResourceType::Workface;
        Activity a=task(1,60);
        ScheduleModel m{{a},{},start,{},QVector<Resource>{face}};
        SpaceRule closedTrue{2,SpaceFlag::Closed,true,0,start};
        SpaceRule closedFalse{2,SpaceFlag::Closed,false,0,start};
        m.site.spaceChanges={closedTrue,closedFalse};
        auto result=SchedulingEngine::calculate(m);
        QVERIFY(result.isComplete());
        QVERIFY(std::any_of(result.factIssues[0].cbegin(),result.factIssues[0].cend(),[](const ScheduleConflict &c){
            return c.code=="SPACE_FACT_CONFLICT" && c.spaceId==2 && c.flag==SpaceFlag::Closed && c.source=="fact";
        }));
        QVERIFY(std::any_of(result.historicalConflicts[0].cbegin(),result.historicalConflicts[0].cend(),
            [](const QString &s){return s.contains("同刻矛盾事实");}));
        // Duplicate identical facts are not a conflict.
        m.site.spaceChanges={closedTrue,closedTrue};
        auto same=SchedulingEngine::calculate(m);
        QVERIFY(!std::any_of(same.factIssues[0].cbegin(),same.factIssues[0].cend(),
            [](const ScheduleConflict &c){return c.code=="SPACE_FACT_CONFLICT";}));
        QVERIFY(same.historicalConflicts.value(0).isEmpty());
        // A task gated by that state is blocked at the conflict and can start after a later confirmation.
        Activity gated=task(2,60);
        gated.requirements={face.requirement()};
        m.tasks={a,gated};
        m.site.spaceChanges={closedTrue,closedFalse};
        m.site.spaceRequirements={SpaceRule{2,SpaceFlag::Closed,false,2,{}}};
        auto blocked=SchedulingEngine::calculate(m);
        QCOMPARE(blocked.status,ScheduleStatus::Partial);
        QVERIFY(blocked.pendingTaskIds.contains(2));
        SpaceRule later{2,SpaceFlag::Closed,false,0,start.addSecs(3600)};
        m.site.spaceChanges={closedTrue,closedFalse,later};
        auto resolved=SchedulingEngine::calculate(m);
        QVERIFY(resolved.isComplete());
        QCOMPARE(resolved.dates[2].start,start.addSecs(3600));
        QVERIFY(resolved.violations.isEmpty());
    }
    void zeroStockTinyDemand(){
        auto entry=[&](int taskId,double quantity,StockKind kind=StockKind::Demand,QDateTime time={}){
            StockEntry e;e.materialId=1;e.kind=kind;e.quantity=quantity;e.unit="t";e.taskId=taskId;e.time=time;return e;
        };
        auto modelFor=[&](double opening,const QVector<StockEntry> &stock){
            Activity a=task(1,60);
            ScheduleModel model{{a},{},start};
            Material material;material.id=1;material.name="砂";material.unit="t";material.openingAt=start;material.openingStock=opening;
            model.site.materials={material};model.site.stock=stock;return model;
        };
        // Zero stock cannot satisfy even a tiny positive demand.
        {
            auto model=modelFor(0,{entry(1,1e-10)});
            auto result=SchedulingEngine::calculate(model);
            QCOMPARE(result.status,ScheduleStatus::Partial);
            QVERIFY(result.pendingTaskIds.contains(1));
            QVERIFY(!result.forecast.contains(1));QVERIFY(!result.reservations.contains(1));
            SchedulingEngine::validate(model,{},result);
            QVERIFY(result.violations.isEmpty());
        }
        // Exact and insufficient micro-stock boundaries.
        {
            auto enough=SchedulingEngine::calculate(modelFor(2e-10,{entry(1,1e-10)}));
            QVERIFY(enough.isComplete());QCOMPARE(enough.reservations[1][1],1e-10);
            auto shortModel=modelFor(5e-11,{entry(1,1e-10)});
            auto shortResult=SchedulingEngine::calculate(shortModel);
            QVERIFY(shortResult.pendingTaskIds.contains(1));QVERIFY(!shortResult.reservations.contains(1));
        }
        // A micro delivery is the gate; historical consumption offsets demand.
        {
            auto deliver=modelFor(0,{entry(1,1e-10),entry(0,1e-10,StockKind::Expected,start.addDays(1))});
            auto arrived=SchedulingEngine::calculate(deliver);
            QVERIFY(arrived.isComplete());QCOMPARE(arrived.dates[1].start,start.addDays(1));
            QCOMPARE(arrived.reservations[1][1],1e-10);
            auto consumed=modelFor(0,{entry(1,1e-10),entry(1,1e-10,StockKind::Consumed,start)});
            auto offset=SchedulingEngine::calculate(consumed);
            QVERIFY(offset.isComplete());QVERIFY(!offset.reservations.contains(1));
        }
        // Common decimal sums must not create a phantom shortage or deficit.
        {
            auto model=modelFor(0.3,{entry(1,0.1),entry(1,0.2)});
            auto result=SchedulingEngine::calculate(model);
            QVERIFY(result.isComplete());QVERIFY(result.violations.isEmpty());
            QCOMPARE(result.reservations[1][1],0.1+0.2);
            auto ledger=modelFor(0.3,{entry(1,0.3),entry(1,0.1,StockKind::Consumed,start.addSecs(600)),
                                      entry(1,0.2,StockKind::Consumed,start.addSecs(600))});
            auto accumulated=SchedulingEngine::calculate(ledger);
            QVERIFY(accumulated.isComplete());
            QVERIFY(accumulated.historicalConflicts.value(0).isEmpty());
            SchedulingEngine::validate(ledger,{},accumulated);
            QVERIFY(accumulated.violations.isEmpty());
        }
        // Scaling all quantities keeps feasibility and dates unchanged.
        for(double factor:{1e-6,1.0,1e6}){
            auto enough=SchedulingEngine::calculate(modelFor(2e-10*factor,{entry(1,1e-10*factor)}));
            QVERIFY(enough.isComplete());QCOMPARE(enough.dates[1].start,start);
            auto shortResult=SchedulingEngine::calculate(modelFor(5e-11*factor,{entry(1,1e-10*factor)}));
            QVERIFY(shortResult.pendingTaskIds.contains(1));
        }
        // The independent validator rejects an over-reservation.
        {
            auto model=modelFor(1e-10,{entry(1,1e-10)});
            auto result=SchedulingEngine::calculate(model);
            QVERIFY(result.isComplete());
            auto forged=result;forged.reservations[1][1]=2e-10;
            SchedulingEngine::validate(model,{},forged);
            QCOMPARE(forged.status,ScheduleStatus::Invalid);QVERIFY(!forged.publishable());
            bool reported=false;
            for(auto &issues:forged.hardIssues)
                for(const auto &c:issues)if(c.code=="RESERVATION_MISMATCH" || c.code=="STOCK_DEFICIT")reported=true;
            QVERIFY(reported);
        }
        // Tiny historical negative stock remains an explicit fact diagnostic.
        {
            auto model=modelFor(0,{entry(1,1e-10),entry(1,1e-10,StockKind::Consumed,start.addSecs(600))});
            auto result=SchedulingEngine::calculate(model);
            QVERIFY(result.isComplete());
            QVERIFY(!result.historicalConflicts.value(0).isEmpty());
            QVERIFY(std::any_of(result.factIssues[0].cbegin(),result.factIssues[0].cend(),
                [](const ScheduleConflict &c){return c.code=="NEGATIVE_STOCK";}));
        }
    }
    void zeroCapacityTinyDemand(){
        auto modelFor=[&](double capacity,double demand,int count=1,int minutes=60){
            Resource equipment;equipment.id=7;equipment.name="设备";equipment.type=ResourceType::Equipment;equipment.capacity=capacity;
            QVector<Activity> tasks;
            for(int i=1;i<=count;++i){
                auto a=task(i,minutes);a.resources={equipment};a.resources[0].demand=demand;tasks.append(a);
            }
            return ScheduleModel{tasks,{},start,{},QVector<Resource>{equipment}};
        };
        // Zero capacity cannot absorb a tiny positive demand.
        {
            auto model=modelFor(0,1e-10);
            auto result=SchedulingEngine::calculate(model);
            QCOMPARE(result.status,ScheduleStatus::Infeasible);
            QVERIFY(!result.publishable());QVERIFY(result.pendingTaskIds.contains(1));
            QVERIFY(result.forecast.isEmpty());QVERIFY(result.impossible.contains(1));
        }
        // A legitimate daily increase opens only the covered day.
        {
            Resource equipment;equipment.id=7;equipment.name="设备";equipment.type=ResourceType::Equipment;equipment.capacity=0;
            equipment.dailyCapacity[start.addDays(1).date()]=1;
            Activity a=task(1,60);a.resources={equipment};a.resources[0].demand=1e-10;
            ScheduleModel model{{a},{},start,{},QVector<Resource>{equipment}};
            auto result=SchedulingEngine::calculate(model);
            QVERIFY(result.isComplete());
            QCOMPARE(result.dates[1].start,start.addDays(1));
            QCOMPARE(result.dates[1].finish,start.addDays(1).addSecs(3600));
            SchedulingEngine::validate(model,{},result);
            QVERIFY(result.violations.isEmpty());
        }
        // Micro capacity fit/exceed and overlapping micro demands.
        QVERIFY(SchedulingEngine::calculate(modelFor(1e-10,1e-10)).isComplete());
        QVERIFY(!SchedulingEngine::calculate(modelFor(5e-11,1e-10)).publishable());
        {
            auto model=modelFor(2e-10,1e-10,3,60);
            auto result=SchedulingEngine::calculate(model);
            QVERIFY(result.isComplete());
            QCOMPARE(result.dates[1].start,start);QCOMPARE(result.dates[2].start,start);
            QCOMPARE(result.dates[3].start,start.addSecs(3600));
            SchedulingEngine::validate(model,{},result);
            QVERIFY(result.violations.isEmpty());
        }
        // Allow-overload is diagnostic only and never publishable.
        {
            auto model=modelFor(0,1e-10);
            ScheduleOptions options;options.resourceLevelingMode=ResourceLevelingMode::AllowOverload;
            auto result=SchedulingEngine::calculate(model,options);
            QCOMPARE(result.status,ScheduleStatus::Diagnostic);QVERIFY(!result.publishable());
            QVERIFY(result.dates.contains(1));
            SchedulingEngine::validate(model,options,result);
            QCOMPARE(result.status,ScheduleStatus::Diagnostic);QVERIFY(!result.publishable());
        }
        // Workfaces cannot be relaxed and zero-demand access is legal.
        {
            Resource face;face.id=8;face.name="作业面";face.type=ResourceType::Workface;face.capacity=0;face.demand=1e-10;
            Activity a=task(1,60);a.resources={face};
            ScheduleModel model{{a},{},start,{},QVector<Resource>{face}};
            ScheduleOptions options;options.resourceLevelingMode=ResourceLevelingMode::AllowOverload;
            auto blocked=SchedulingEngine::calculate(model,options);
            QCOMPARE(blocked.status,ScheduleStatus::Infeasible);QVERIFY(!blocked.publishable());
            Resource road;road.id=9;road.name="通道";road.type=ResourceType::Access;road.capacity=0;
            Activity passage=task(2,60);passage.spatialOccupancy=SpatialOccupancy::Normal;passage.resources={road};
            ScheduleModel open{{passage},{},start,{},QVector<Resource>{road}};
            auto allowed=SchedulingEngine::calculate(open);
            QVERIFY(allowed.isComplete());
            SchedulingEngine::validate(open,{},allowed);
            QVERIFY(allowed.violations.isEmpty());
        }
        // The independent validator rejects a forged zero-capacity positive occupancy.
        {
            auto model=modelFor(1,1e-10);
            auto result=SchedulingEngine::calculate(model);
            QVERIFY(result.isComplete());
            model.availableResources->first().capacity=0;
            for(auto &resource:model.tasks[0].resources)if(resource.id==7)resource.capacity=0;
            SchedulingEngine::validate(model,{},result);
            QCOMPARE(result.status,ScheduleStatus::Invalid);QVERIFY(!result.publishable());
            QVERIFY(std::any_of(result.hardIssues[0].cbegin(),result.hardIssues[0].cend(),
                [](const ScheduleConflict &c){return c.code=="CAPACITY_EXCEEDED";}));
        }
        // Scaling all capacities and demands keeps the schedule unchanged.
        for(double factor:{1e-6,1.0,1e6}){
            auto model=modelFor(2e-10*factor,1e-10*factor,3,60);
            auto result=SchedulingEngine::calculate(model);
            QVERIFY(result.isComplete());
            QCOMPARE(result.dates[1].start,start);QCOMPARE(result.dates[2].start,start);
            QCOMPARE(result.dates[3].start,start.addSecs(3600));
        }
    }
    void stockHistoryDoesNotHideShortage(){
        Activity history=task(1,60),pending=task(2,60);
        ScheduleModel model{{history,pending},{},start};
        Material material;material.id=1;material.name="砂";material.unit="t";material.openingAt=start;material.openingStock=1e9;
        model.site.materials={material};
        auto entry=[&](int taskId,StockKind kind,double quantity,QDateTime time={}){
            StockEntry e;e.materialId=1;e.kind=kind;e.quantity=quantity;e.unit="t";e.taskId=taskId;e.time=time;return e;
        };
        model.site.stock={entry(1,StockKind::Consumed,1e9,start.addSecs(600)),entry(2,StockKind::Demand,1)};
        auto result=SchedulingEngine::calculate(model);
        QCOMPARE(result.status,ScheduleStatus::Partial);
        QVERIFY(result.pendingTaskIds.contains(2));
        QVERIFY(!result.forecast.contains(2));
        QVERIFY(!result.reservations.contains(2));
        QVERIFY(result.forecast.contains(1));
        SchedulingEngine::validate(model,{},result);
        QVERIFY(result.violations.isEmpty());
    }
    void outstandingRetainsSmallRemainder(){
        Activity a=task(1,60);
        ScheduleModel model{{a},{},start};
        Material material;material.id=1;material.name="砂";material.unit="t";material.openingAt=start;material.openingStock=1e9+1;
        model.site.materials={material};
        auto entry=[&](StockKind kind,double quantity,QDateTime time={}){
            StockEntry e;e.materialId=1;e.kind=kind;e.quantity=quantity;e.unit="t";e.taskId=1;e.time=time;return e;
        };
        model.site.stock={entry(StockKind::Demand,1e9+1),entry(StockKind::Consumed,1e9,start.addSecs(600))};
        auto result=SchedulingEngine::calculate(model);
        QVERIFY2(result.isComplete(),qPrintable(result.violations.value(0).join(";")));
        QCOMPARE(result.reservations.value(1).value(1),1.0);
        SchedulingEngine::validate(model,{},result);
        QVERIFY(result.violations.isEmpty());
    }
    void historicalDeficitAfterLargeFlow(){
        Activity a=task(1,60);
        ScheduleModel model{{a},{},start};
        Material material;material.id=1;material.name="砂";material.unit="t";material.openingAt=start;material.openingStock=1e9;
        model.site.materials={material};
        StockEntry consumed;consumed.materialId=1;consumed.kind=StockKind::Consumed;consumed.quantity=1e9+1;
        consumed.unit="t";consumed.taskId=1;consumed.time=start.addSecs(600);
        model.site.stock={consumed};
        const auto original=model.site.stock;
        auto result=SchedulingEngine::calculate(model);
        QVERIFY(result.isComplete());
        QVERIFY(std::any_of(result.factIssues[0].cbegin(),result.factIssues[0].cend(),
            [](const ScheduleConflict &c){return c.code=="NEGATIVE_STOCK" && c.materialId==1;}));
        QVERIFY(!result.historicalConflicts.value(0).isEmpty());
        QVERIFY(result.historicalConflicts.value(0).join(";").contains("实际负库存"));
        QCOMPARE(model.site.stock.size(),original.size());
        QCOMPARE(model.site.stock.first().quantity,original.first().quantity);
        QCOMPARE(model.site.stock.first().kind,original.first().kind);
    }
    void forecastDeficitAfterLargeFlow(){
        Activity history=task(1,60),needy=task(2,60);
        ScheduleModel model{{history,needy},{},start};
        Material material;material.id=1;material.name="砂";material.unit="t";material.openingAt=start;material.openingStock=1e9+1;
        model.site.materials={material};
        auto entry=[&](int taskId,StockKind kind,double quantity,QDateTime time={}){
            StockEntry e;e.materialId=1;e.kind=kind;e.quantity=quantity;e.unit="t";e.taskId=taskId;e.time=time;return e;
        };
        model.site.stock={entry(1,StockKind::Consumed,1e9,start.addSecs(600)),entry(2,StockKind::Demand,1)};
        auto result=SchedulingEngine::calculate(model);
        QVERIFY2(result.isComplete(),qPrintable(result.violations.value(0).join(";")));
        QCOMPARE(result.reservations.value(2).value(1),1.0);
        auto forged=result;
        forged.reservations[2][1]=2.0;
        SchedulingEngine::validate(model,{},forged);
        QCOMPARE(forged.status,ScheduleStatus::Invalid);
        QVERIFY(!forged.publishable());
        bool deficit=false;
        for(const auto &issues:forged.hardIssues)
            for(const auto &c:issues)if(c.code=="STOCK_DEFICIT" && c.materialId==1)deficit=true;
        QVERIFY(deficit);
    }
    void mixedScaleStockWithDelivery(){
        auto make=[&](double delivery,double opening=1e9){
            Activity history=task(1,60),pending=task(2,60);
            ScheduleModel model{{history,pending},{},start};
            Material material;material.id=1;material.name="砂";material.unit="t";material.openingAt=start;material.openingStock=opening;
            model.site.materials={material};
            StockEntry consumed{1,StockKind::Consumed,1e9,"t",start.addSecs(600),1};
            StockEntry demand{1,StockKind::Demand,1,"t",{},2};
            StockEntry expected{1,StockKind::Expected,delivery,"t",start.addDays(1),0};
            model.site.stock={consumed,demand,expected};
            return model;
        };
        auto enough=make(1);
        auto result=SchedulingEngine::calculate(enough);
        QVERIFY2(result.isComplete(),qPrintable(result.violations.value(0).join(";")));
        QCOMPARE(result.dates[2].start,start.addDays(1));
        QCOMPARE(result.dates[2].finish,start.addDays(1).addSecs(3600));
        QCOMPARE(result.reservations.value(2).value(1),1.0);
        SchedulingEngine::validate(enough,{},result);
        QVERIFY2(result.violations.isEmpty(),qPrintable(result.violations.value(0).join(";")));
        auto shortModel=make(0.5);
        auto shortResult=SchedulingEngine::calculate(shortModel);
        QCOMPARE(shortResult.status,ScheduleStatus::Partial);
        QVERIFY(shortResult.pendingTaskIds.contains(2));
        QVERIFY(!shortResult.forecast.contains(2));
        QVERIFY(!shortResult.reservations.contains(2));
    }
    void decimalCancellationDoesNotCreateFalseShortage(){
        auto entry=[&](int taskId,StockKind kind,double quantity,QDateTime time={}){
            StockEntry e;e.materialId=1;e.kind=kind;e.quantity=quantity;e.unit="t";e.taskId=taskId;e.time=time;return e;
        };
        auto modelFor=[&](double opening,const QVector<StockEntry> &stock){
            Activity a=task(1,60);
            ScheduleModel model{{a},{},start};
            Material material;material.id=1;material.name="砂";material.unit="t";material.openingAt=start;material.openingStock=opening;
            model.site.materials={material};model.site.stock=stock;return model;
        };
        // A fully consumed decimal demand cancels to rounding noise, not a new requirement.
        {
            auto model=modelFor(0.3,{entry(1,StockKind::Demand,0.1),entry(1,StockKind::Demand,0.2),
                                      entry(1,StockKind::Consumed,0.3,start.addSecs(600))});
            auto result=SchedulingEngine::calculate(model);
            QVERIFY2(result.isComplete(),qPrintable(result.violations.value(0).join(";")));
            QVERIFY(result.reservations.isEmpty());
            QVERIFY(result.historicalConflicts.value(0).isEmpty());
            SchedulingEngine::validate(model,{},result);
            QVERIFY(result.violations.isEmpty());
        }
        // Common decimal sums do not create a phantom shortage.
        {
            auto model=modelFor(0.6,{entry(1,StockKind::Demand,0.1),entry(1,StockKind::Demand,0.2),
                                      entry(1,StockKind::Demand,0.3)});
            auto result=SchedulingEngine::calculate(model);
            QVERIFY2(result.isComplete(),qPrintable(result.violations.value(0).join(";")));
            QVERIFY(result.violations.isEmpty());
        }
    }
    void stockMagnitudeAndOrderRegression(){
        auto entry=[&](int taskId,StockKind kind,double quantity,QDateTime time={}){
            StockEntry e;e.materialId=1;e.kind=kind;e.quantity=quantity;e.unit="t";e.taskId=taskId;e.time=time;return e;
        };
        // A unit remainder after a huge flow stays usable.
        auto build=[&](const QVector<StockEntry> &stock){
            Activity history=task(1,60),needy=task(2,60);
            ScheduleModel model{{history,needy},{},start};
            Material material;material.id=1;material.name="砂";material.unit="t";material.openingAt=start;material.openingStock=1e12+1;
            model.site.materials={material};model.site.stock=stock;return model;
        };
        const QVector<StockEntry> forward={entry(1,StockKind::Consumed,1e12,start.addSecs(600)),entry(2,StockKind::Demand,1)};
        const QVector<StockEntry> reversed={forward.last(),forward.first()};
        auto first=SchedulingEngine::calculate(build(forward));
        auto second=SchedulingEngine::calculate(build(reversed));
        QVERIFY2(first.isComplete(),qPrintable(first.violations.value(0).join(";")));
        QVERIFY2(second.isComplete(),qPrintable(second.violations.value(0).join(";")));
        QCOMPARE(first.dates,second.dates);
        QCOMPARE(first.reservations,second.reservations);
        QCOMPARE(first.reservations.value(2).value(1),1.0);
    }
    void capacityHistoryDoesNotHideZeroLimit(){
        const auto day1=start.date();
        Resource equipment;equipment.id=7;equipment.name="设备";equipment.type=ResourceType::Equipment;equipment.capacity=1;
        equipment.dailyCapacity[day1]=1000000000;
        Activity big=task(1,60),small=task(2,60);
        big.resources={equipment};big.resources[0].demand=1e9;
        small.resources={equipment};small.resources[0].demand=1;
        small.earliestStart=start.addDays(1);
        ScheduleModel model{{big,small},{},start,{},QVector<Resource>{equipment}};
        auto result=SchedulingEngine::calculate(model);
        QVERIFY2(result.isComplete(),qPrintable(result.reasons.value(2)));
        QCOMPARE(result.dates[1].start,start);QCOMPARE(result.dates[1].finish,start.addSecs(3600));
        QCOMPARE(result.dates[2].start,start.addDays(1));
        SchedulingEngine::validate(model,{},result);
        QVERIFY2(result.violations.isEmpty(),qPrintable(result.violations.value(0).join(";")));
        // Day one keeps its large override; day two falls to zero capacity in the validation model.
        model.availableResources->first().capacity=0;
        for(auto &t:model.tasks)for(auto &r:t.resources)if(r.id==7)r.capacity=0;
        SchedulingEngine::validate(model,{},result);
        QCOMPARE(result.status,ScheduleStatus::Invalid);
        QVERIFY(!result.publishable());
        bool flagged=false;
        for(const auto &issues:result.hardIssues)
            for(const auto &c:issues)if(c.code=="CAPACITY_EXCEEDED" && c.resourceId==7 && c.source=="forecast")flagged=true;
        QVERIFY(flagged);
    }
    void capacityMixedActualAndForecast(){
        const auto day1=start.date();
        Resource equipment;equipment.id=7;equipment.name="设备";equipment.type=ResourceType::Equipment;equipment.capacity=1;
        equipment.dailyCapacity[day1]=1000000000;
        Activity fact=task(1,60),pending=task(2,60);
        fact.resources={equipment};fact.resources[0].demand=1e9;
        fact.execution.status=ExecutionStatus::Completed;
        fact.execution.actualStart=start;fact.execution.actualFinish=start.addSecs(3600);
        fact.execution.actualDemand[7]=1e9;
        fact.execution.actualOccupancy[7]={{start,fact.execution.actualFinish}};
        pending.resources={equipment};pending.resources[0].demand=1;
        pending.earliestStart=start.addDays(1);
        ScheduleModel model{{fact,pending},{},start,{},QVector<Resource>{equipment}};
        auto result=SchedulingEngine::calculate(model);
        QVERIFY2(result.isComplete(),qPrintable(result.reasons.value(2)));
        QCOMPARE(result.dates[2].start,start.addDays(1));
        SchedulingEngine::validate(model,{},result);
        QVERIFY2(result.violations.isEmpty(),qPrintable(result.violations.value(0).join(";")));
        model.availableResources->first().capacity=0;
        for(auto &t:model.tasks)for(auto &r:t.resources)if(r.id==7)r.capacity=0;
        SchedulingEngine::validate(model,{},result);
        QCOMPARE(result.status,ScheduleStatus::Invalid);
        bool factFlagged=false,forecastFlagged=false;
        for(const auto &issues:result.factIssues)
            for(const auto &c:issues)if(c.code=="CAPACITY_EXCEEDED")factFlagged=true;
        for(const auto &issues:result.hardIssues)
            for(const auto &c:issues)if(c.code=="CAPACITY_EXCEEDED" && c.source=="forecast" && c.window.start==start.addDays(1))forecastFlagged=true;
        QVERIFY(!factFlagged);
        QVERIFY(forecastFlagged);
    }
    void capacitySameInstantMixedMagnitude(){
        const auto day1=start.date(),day2=day1.addDays(1);
        Resource equipment;equipment.id=7;equipment.name="设备";equipment.type=ResourceType::Equipment;equipment.capacity=1;
        equipment.dailyCapacity[day1]=1000000000;
        Activity big=task(1,60),micro=task(2,60);
        big.calendar=micro.calendar=CalendarType::Elapsed;
        big.earliestStart=civil(day1,QTime(23,0));
        micro.earliestStart=civil(day2,QTime(0,0));
        big.resources={equipment};big.resources[0].demand=1e9;
        micro.resources={equipment};micro.resources[0].demand=1e-10;
        ScheduleModel model{{big,micro},{},start,{},QVector<Resource>{equipment}};
        auto result=SchedulingEngine::calculate(model);
        QVERIFY2(result.isComplete(),qPrintable(result.reasons.value(2)));
        QCOMPARE(result.dates[1].finish,result.dates[2].start);
        QCOMPARE(result.dates[2].start,civil(day2,QTime(0,0)));
        SchedulingEngine::validate(model,{},result);
        QVERIFY2(result.violations.isEmpty(),qPrintable(result.violations.value(0).join(";")));
        model.availableResources->first().capacity=0;
        for(auto &t:model.tasks)for(auto &r:t.resources)if(r.id==7)r.capacity=0;
        SchedulingEngine::validate(model,{},result);
        QCOMPARE(result.status,ScheduleStatus::Invalid);
        bool flagged=false;
        for(const auto &issues:result.hardIssues)
            for(const auto &c:issues)if(c.code=="CAPACITY_EXCEEDED" && c.window.start==civil(day2,QTime(0,0)))flagged=true;
        QVERIFY(flagged);
    }
    void capacityDailyDropAndRestore(){
        const auto day1=start.date(),day2=day1.addDays(1),day3=day1.addDays(2);
        Resource equipment;equipment.id=7;equipment.name="设备";equipment.type=ResourceType::Equipment;equipment.capacity=1;
        equipment.dailyCapacity[day1]=4;
        equipment.dailyCapacity[day3]=4;
        Activity a=task(1,60),b=task(2,60),c=task(3,60);
        a.resources={equipment};a.resources[0].demand=4;
        b.resources={equipment};b.resources[0].demand=1;b.earliestStart=start.addDays(1);
        c.resources={equipment};c.resources[0].demand=4;c.earliestStart=start.addDays(2);
        ScheduleModel model{{a,b,c},{},start,{},QVector<Resource>{equipment}};
        const auto originalModel=model;
        auto result=SchedulingEngine::calculate(model);
        QVERIFY2(result.isComplete(),qPrintable(result.reasons.value(2)));
        QCOMPARE(result.dates[1].start,start);
        QCOMPARE(result.dates[2].start,start.addDays(1));
        QCOMPARE(result.dates[3].start,start.addDays(2));
        SchedulingEngine::validate(model,{},result);
        QVERIFY2(result.violations.isEmpty(),qPrintable(result.violations.value(0).join(";")));
        model.availableResources->first().capacity=0;
        for(auto &t:model.tasks)for(auto &r:t.resources)if(r.id==7)r.capacity=0;
        auto flagged=result;
        SchedulingEngine::validate(model,{},flagged);
        QCOMPARE(flagged.status,ScheduleStatus::Invalid);
        bool day2Flag=false,otherFlag=false;
        for(const auto &issues:flagged.hardIssues)
            for(const auto &c:issues)if(c.code=="CAPACITY_EXCEEDED"){
                if(c.window.start==start.addDays(1))day2Flag=true;else otherFlag=true;
            }
        QVERIFY(day2Flag);QVERIFY(!otherFlag);
        // Restoring the covered day returns to a clean valid schedule; day three is unaffected.
        auto clean=result;
        SchedulingEngine::validate(originalModel,{},clean);
        QVERIFY(clean.violations.isEmpty());
        QCOMPARE(clean.status,ScheduleStatus::Feasible);
        Q_UNUSED(day2);
    }
    void capacityMixedMagnitudeOracle(){
        std::mt19937_64 rng(20261225);
        auto time=[&](int i){return start.addSecs(i*900);};
        const QVector<long long> magnitudes{1,2,5,10,100,100000,10000000000LL};
        struct Exact {
            QDateTime start,finish;long long tenths;int id;
        };
        auto oracle=[&](const QVector<Exact> &rows,const Span &window,long long demand,long long cap){
            QVector<Exact> overlaps;
            for(const auto &a:rows)if(a.start<a.finish && a.start<window.finish && window.start<a.finish)overlaps.append(a);
            if(overlaps.isEmpty())return QVector<int>{};
            QVector<QDateTime> points;
            points.append(window.start);points.append(window.finish);
            for(const auto &a:overlaps){points.append(std::max(a.start,window.start));points.append(std::min(a.finish,window.finish));}
            std::sort(points.begin(),points.end());points.erase(std::unique(points.begin(),points.end()),points.end());
            for(qsizetype i=0;i+1<points.size();++i){
                QVector<int> active;long long total=demand;
                for(const auto &a:overlaps)if(a.start<points[i+1] && points[i]<a.finish){active.append(a.id);total+=a.tenths;}
                // capacityBlockers only evaluates after an overlap endpoint, so
                // an interval without any active allocation yields no blockers.
                if(active.isEmpty())continue;
                if(total>cap)return active;
            }
            return QVector<int>{};
        };
        for(int trial=0;trial<4000;++trial){
            int count=int(rng()%12);
            QVector<Exact> rows;QVector<Allocation> allocations;
            for(int id=1;id<=count;++id){
                int from=int(rng()%12);
                int to=from+int(rng()%9);
                long long tenths=magnitudes[size_t(rng()%magnitudes.size())];
                rows.append({time(from),time(to),tenths,id});
                allocations.append({time(from),time(to),double(tenths)/10.0,id});
            }
            int from=int(rng()%8);
            Span window{time(from),time(from+int(rng()%12))};
            long long demand=magnitudes[size_t(rng()%magnitudes.size())];
            long long total=demand;for(const auto &a:rows)if(a.start<a.finish && a.start<window.finish && window.start<a.finish)total+=a.tenths;
            long long cap;
            switch(trial%4){
                case 0:cap=total;break;
                case 1:cap=std::max(0LL,total-1);break;
                case 2:cap=total/2;break;
                default:cap=total+50;break;
            }
            const double demandValue=double(demand)/10.0,capacityValue=double(cap)/10.0;
            auto expectedIds=oracle(rows,window,demand,cap);
            auto blockers=capacityBlockers(allocations,window,demandValue,capacityValue);
            QCOMPARE(blockers.size(),expectedIds.size());
            for(int i=0;i<blockers.size();++i)QCOMPARE(blockers[i].taskId,expectedIds[i]);
            // Insertion order must not change the verdict.
            QVector<int> order(rows.size());
            for(int i=0;i<order.size();++i)order[i]=i;
            std::shuffle(order.begin(),order.end(),rng);
            QVector<Exact> shuffledRows;QVector<Allocation> shuffledAllocations;
            for(int index:order){shuffledRows.append(rows[index]);shuffledAllocations.append(allocations[index]);}
            auto shuffledExpected=oracle(shuffledRows,window,demand,cap);
            auto shuffledBlockers=capacityBlockers(shuffledAllocations,window,demandValue,capacityValue);
            QCOMPARE(shuffledBlockers.size(),shuffledExpected.size());
            for(int i=0;i<shuffledBlockers.size();++i)QCOMPARE(shuffledBlockers[i].taskId,shuffledExpected[i]);
        }
    }
    void capacityNoFalseOverload(){
        Resource equipment;equipment.id=7;equipment.name="设备";equipment.type=ResourceType::Equipment;equipment.capacity=0.3;
        Activity a=task(1,60),b=task(2,60);
        a.resources={equipment};a.resources[0].demand=0.1;
        b.resources={equipment};b.resources[0].demand=0.2;
        ScheduleModel model{{a,b},{},start,{},QVector<Resource>{equipment}};
        auto result=SchedulingEngine::calculate(model);
        QVERIFY2(result.isComplete(),qPrintable(result.reasons.value(2)));
        QCOMPARE(result.dates[1].start,start);QCOMPARE(result.dates[2].start,start);
        QVERIFY(result.violations.isEmpty());
        // Overload diagnostics remain explicitly non-publishable.
        Activity heavy=task(3,60);heavy.resources={equipment};heavy.resources[0].demand=0.4;
        ScheduleOptions options;options.resourceLevelingMode=ResourceLevelingMode::AllowOverload;
        ScheduleModel diagnostic{{heavy},{},start,{},QVector<Resource>{equipment}};
        auto flagged=SchedulingEngine::calculate(diagnostic,options);
        QCOMPARE(flagged.status,ScheduleStatus::Diagnostic);
        QVERIFY(!flagged.publishable());
        SchedulingEngine::validate(diagnostic,options,flagged);
        QCOMPARE(flagged.status,ScheduleStatus::Diagnostic);
        QVERIFY(!flagged.publishable());
    }
    void zeroWorkdayLagBoundaries(){
        auto prep=task(1,240);
        auto natural=task(2,120);natural.type=ActivityType::Waiting;natural.calendar=CalendarType::Elapsed;
        auto event=task(3,0);event.type=ActivityType::Milestone;event.eventStatus=EventStatus::Derived;event.calendar=CalendarType::Elapsed;
        auto working=task(4,60);
        const auto noon=civil(start.date(),QTime(12,0));
        for(auto calendar:{LagCalendar::Workday,LagCalendar::CalendarDay}){
            ScheduleModel model{{prep,natural,event,working},
                {{1,2,0,calendar},{1,3,0,calendar},{1,4,0,calendar}},start};
            auto result=SchedulingEngine::calculate(model);
            QVERIFY(result.isComplete());
            QCOMPARE(result.dates[1].finish,noon);
            QCOMPARE(result.dates[2].start,noon);QCOMPARE(result.dates[2].finish,noon.addSecs(2*3600));
            QCOMPARE(result.dates[3].start,noon);QCOMPARE(result.dates[3].finish,noon);
            QCOMPARE(result.dates[4].start,noon.addSecs(3600));
            SchedulingEngine::validate(model,{},result);
            QVERIFY2(result.violations.isEmpty(),qPrintable(result.violations.value(4).join(";")));
            bool control=false;
            for(const auto &cause:result.causes.value(2))
                if(cause.code=="FS" && cause.readyAt==noon && cause.binding && cause.blockers.contains(1))control=true;
            QVERIFY2(control,"natural successor FS control bound must remain 12:00");
            auto legacy=result;legacy.causes.clear();legacy.termination.clear();
            auto chain=criticalPath(model.tasks,model.dependencies,legacy,model.calendar);
            QVERIFY(chain.processLinks.contains({1,2}));
            QVERIFY(chain.processLinks.contains({1,4}));
            ScheduleModel eventModel{{prep,event},{{1,3,0,calendar}},start};
            auto eventResult=SchedulingEngine::calculate(eventModel);
            eventResult.causes.clear();eventResult.termination.clear();
            auto eventChain=criticalPath(eventModel.tasks,eventModel.dependencies,eventResult,eventModel.calendar);
            QVERIFY(eventChain.processLinks.contains({1,3}));
            auto forged=result;
            forged.dates[2].start=civil(start.date(),QTime(11,50));
            forged.forecast[2]=forged.dates[2];
            SchedulingEngine::validate(model,{},forged);
            QVERIFY(std::any_of(forged.hardIssues[2].cbegin(),forged.hardIssues[2].cend(),
                [](const ScheduleConflict &c){return c.code=="FS_VIOLATION";}));
            QVERIFY(!forged.publishable());
        }
        // Positive working-day lag still accumulates calendar minutes and aligns working successors.
        {
            ScheduleModel model{{prep,natural,event,working},
                {{1,2,0.5,LagCalendar::Workday},{1,3,0.5,LagCalendar::Workday},{1,4,0.5,LagCalendar::Workday}},start};
            auto result=SchedulingEngine::calculate(model);
            QVERIFY(result.isComplete());
            const auto five=civil(start.date(),QTime(17,0));
            QCOMPARE(result.dates[2].start,five);QCOMPARE(result.dates[2].finish,five.addSecs(2*3600));
            QCOMPARE(result.dates[3].start,five);
            QCOMPARE(result.dates[4].start,start.addDays(1));
            SchedulingEngine::validate(model,{},result);
            QVERIFY(result.violations.isEmpty());
        }
        // End-of-day and weekend boundaries keep elapsed work continuous and align working work.
        {
            const auto friday=civil(QDate(2026,12,25),QTime(13,0));
            auto work=task(1,240);
            auto wait=task(2,60);wait.type=ActivityType::Waiting;wait.calendar=CalendarType::Elapsed;
            auto gate=task(3,0);gate.type=ActivityType::Milestone;gate.calendar=CalendarType::Elapsed;
            auto next=task(4,60);
            ScheduleModel model{{work,wait,gate,next},
                {{1,2,0,LagCalendar::Workday},{1,3,0,LagCalendar::Workday},{1,4,0,LagCalendar::Workday}},friday};
            auto result=SchedulingEngine::calculate(model);
            QVERIFY(result.isComplete());
            const auto close=civil(QDate(2026,12,25),QTime(17,0));
            QCOMPARE(result.dates[1].finish,close);
            QCOMPARE(result.dates[2].start,close);QCOMPARE(result.dates[2].finish,close.addSecs(3600));
            QCOMPARE(result.dates[3].start,close);
            QCOMPARE(result.dates[4].start,civil(QDate(2026,12,28),QTime(8,0)));
            SchedulingEngine::validate(model,{},result);
            QVERIFY(result.violations.isEmpty());
        }
        // A natural activity with a shared crew still fits the crew's continuous window.
        {
            Resource crewResource;crewResource.id=9;crewResource.name="综合班";crewResource.type=ResourceType::Crew;crewResource.skills={"杂工"};
            auto crewWait=task(5,60);crewWait.type=ActivityType::Waiting;crewWait.calendar=CalendarType::Elapsed;
            crewWait.crewRequired=true;crewWait.trade="杂工";
            const auto afternoon=civil(start.date(),QTime(13,0));
            ScheduleModel model{{prep,crewWait},{{1,5,0,LagCalendar::Workday}},start,{},QVector<Resource>{crewResource}};
            auto result=SchedulingEngine::calculate(model);
            QVERIFY(result.isComplete());
            QCOMPARE(result.dates[5].start,afternoon);QCOMPARE(result.dates[5].finish,afternoon.addSecs(3600));
            QCOMPARE(result.crewAssignments.value(5),9);
            SchedulingEngine::validate(model,{},result);
            QVERIFY(result.violations.isEmpty());
        }
    }
};
QTEST_GUILESS_MAIN(EngineTests)
#include "engine_tests.moc"
