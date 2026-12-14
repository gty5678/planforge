#include <QtTest>
#include "planforge/network_data.h"
using namespace pf;
class NetworkTests:public QObject {
    Q_OBJECT
    static Activity task(int id,std::optional<int> parent=std::nullopt){Activity task;task.id=id;task.parentId=parent;task.name=QString::number(id);return task;}
    static Span span(int startDay,int finishDay){return {civil(QDate(2026,9,startDay),QTime(8,0)),civil(QDate(2026,9,finishDay),QTime(17,0))};}
private slots:
    void onlyScheduledLeavesAreDrawn() {
        QVector<Activity> tasks{task(1),task(2,1),task(3,1),task(4)};ScheduleResult schedule;schedule.dates={{1,span(7,8)},{2,span(7,7)},{3,span(8,8)}};
        auto leaves=leafScheduledTasks(tasks,schedule);QCOMPARE(leaves.size(),2);QCOMPARE(leaves[0].id,2);QCOMPARE(leaves[1].id,3);
    }
    void parallelActivitiesUseSeparateLanesAndLaterWorkReusesOne() {
        QVector<Activity> tasks{task(1),task(2),task(3)};ScheduleResult schedule;schedule.dates={{1,span(7,8)},{2,{civil(QDate(2026,9,7),QTime(13,0)),civil(QDate(2026,9,9),QTime(17,0))}},{3,span(11,11)}};
        auto lanes=assignTimeLanes(tasks,schedule);QVERIFY(lanes[1]!=lanes[2]);QCOMPARE(lanes[1],lanes[3]);
    }
    void segmentChildrenCollapseButPlainLeafStaysVisible() {
        QVector<Activity> tasks{task(100),task(10,100),task(11,10),task(12,10),task(20,100)};ScheduleResult schedule;schedule.dates={{100,span(7,12)},{10,span(7,10)},{11,span(7,8)},{12,span(9,10)},{20,span(11,12)}};
        auto network=collapsedNetworkData(tasks,{},schedule);QCOMPARE(network.tasks.size(),2);QCOMPARE(network.tasks[0].id,10);QCOMPARE(network.tasks[1].id,20);QCOMPARE(network.sourceToDisplay[11],10);QCOMPARE(network.sourceToDisplay[12],10);QCOMPARE(network.sourceToDisplay[20],20);
    }
    void relationsCollapseAndNeverBecomeSelfLinks() {
        QVector<Activity> tasks{task(10),task(11,10),task(12,10),task(20),task(21,20),task(22,20)};ScheduleResult schedule;schedule.dates={{10,span(7,10)},{11,span(7,8)},{12,span(9,10)},{20,span(11,14)},{21,span(11,12)},{22,span(13,14)}};
        QVector<Dependency> dependencies{{11,21},{12,22},{11,12}};auto network=collapsedNetworkData(tasks,dependencies,schedule);QCOMPARE(network.dependencies.size(),1);const auto &d=network.dependencies.first();QCOMPARE(d.relation.predecessor,10);QCOMPARE(d.relation.successor,20);QCOMPARE(d.collapsedCount,2);
    }
    void parallelLinksCollapseAndPendingSummariesStayHidden() {
        QVector<Activity> tasks{task(10),task(11,10),task(12,10),task(20)};ScheduleResult schedule;schedule.dates={{11,span(7,8)},{20,span(9,9)}};
        auto hidden=collapsedNetworkData(tasks,{{11,20}},schedule);QCOMPARE(hidden.tasks.size(),1);QVERIFY(hidden.dependencies.isEmpty());
        schedule.status=ScheduleStatus::Partial;auto partial=collapsedNetworkData(tasks,{{11,20}},schedule);
        QCOMPARE(partial.tasks.size(),2);QCOMPARE(partial.dependencies.size(),1);QCOMPARE(partial.sourceToDisplay[11],11);
        schedule.dates[10]=span(7,8);auto network=collapsedNetworkData(tasks,{{11,20},{12,20}},schedule);QCOMPARE(network.dependencies.size(),1);QCOMPARE(network.dependencies.first().collapsedCount,2);
    }
};
QTEST_GUILESS_MAIN(NetworkTests)
#include "network_tests.moc"
