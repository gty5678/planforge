#pragma once
#include "model.h"
namespace pf {
struct CollapsedDependency {Dependency relation;int collapsedCount=1;};
struct NetworkData {
    QVector<Activity> tasks;
    QVector<CollapsedDependency> dependencies;
    QMap<int,int> sourceToDisplay;
};
QVector<Activity> leafScheduledTasks(const QVector<Activity> &tasks,const ScheduleResult &schedule);
NetworkData collapsedNetworkData(const QVector<Activity> &tasks,const QVector<Dependency> &dependencies,const ScheduleResult &schedule);
QMap<int,int> assignTimeLanes(const QVector<Activity> &tasks,const ScheduleResult &schedule,double clearanceDays=1.25);
}
