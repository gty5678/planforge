#include "planforge/scheduler.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>

using namespace pf;
namespace {
ScheduleModel scenario(int size,bool dense=false,bool site=false){
    ScheduleModel m;
    m.projectStart=civil(QDate(2026,11,2),QTime(8,0));
    Resource shared;
    shared.id=1;
    shared.type=site?ResourceType::Workface:ResourceType::Equipment;
    if(dense || site)m.availableResources=QVector<Resource>{shared};
    if(site){
        Activity delivery;
        delivery.id=size+1;
        delivery.durationMinutes=0;
        delivery.type=ActivityType::Milestone;
        delivery.eventStatus=EventStatus::Planned;
        delivery.eventTime=m.projectStart.addDays(1);
        m.tasks.append(delivery);
        m.site.materials={{1,"砂浆","袋",m.projectStart,0}};
        m.site.stock={{1,StockKind::Expected,double(size),"袋",{},delivery.id}};
        m.site.spaceChanges={{1,SpaceFlag::Accessible,true,delivery.id,{}}};
    }
    for(int i=1;i<=size;++i){
        Activity task;
        task.id=i;
        task.durationMinutes=30;
        if(dense)task.requirements.append(shared.requirement());
        else if(i>1)m.dependencies.append({i-1,i});
        if(site){
            m.site.spaceRequirements.append({1,SpaceFlag::Accessible,true,i,{}});
            m.site.stock.append({1,StockKind::Demand,1,"袋",{},i});
        }
        m.tasks.append(task);
    }
    return m;
}
bool measure(QString name,const ScheduleModel &m){
    QElapsedTimer timer;
    timer.start();
    auto r=SchedulingEngine::calculate(m);
    auto ms=timer.nsecsElapsed()/1e6;
    const QStringList statuses{"feasible","partial","infeasible","diagnostic","invalid","cancelled"};
    QJsonObject row{{"scenario",name},{"tasks",m.tasks.size()},{"elapsed_ms",ms},
        {"status",statuses.value(int(r.status))},{"termination",r.termination},
        {"verified",r.verified},{"candidates",r.candidates},{"pending",r.objectives.pending},
        {"scheduled",r.objectives.scheduled},{"finish",r.objectives.finish.toString(Qt::ISODate)},
        {"switches",r.objectives.switches},{"violations",r.violations.size()}};
    puts(QJsonDocument(row).toJson(QJsonDocument::Compact).constData());
    return r.isComplete();
}
}
int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
    bool ok=measure("chain_1k",scenario(1000));
    ok&=measure("chain_10k",scenario(10000));
    ok&=measure("dense_equipment",scenario(200,true));
    ok&=measure("event_stock_space",scenario(300,false,true));
    return ok?0:1;
}
