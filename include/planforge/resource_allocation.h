#pragma once
#include "calendar.h"

namespace pf {
struct Allocation { QDateTime start; QDateTime finish; double demand; int taskId; QVector<Span> productiveIntervals{}; };
using Allocations = QMap<int, QVector<Allocation>>;
QVector<Span> occupancyIntervals(const Resource &resource,Span span,const QVector<Span> &work,QDateTime retainedFrom={});
struct ResourceSlot {
    QVector<ScheduleConflict> conflicts,conditions;
    Span dates;
    QSet<QString> delayed;
    QSet<QString> calendarDelayed;
    QSet<QString> overloaded;
    QVector<Span> productiveIntervals;
    QSet<QString> capacityExceeded;
    bool unavailable=false;
};
bool usesWorkCalendar(const Activity &task,const WorkCalendar &calendar);
Span finishForTask(const Activity &task,QDateTime start,const WorkCalendar &calendar);
QVector<Resource> taskResources(const Activity &task);
QDateTime closureEnd(const Resource &resource,Span part);
WorkCalendar resourceCalendar(const WorkCalendar &calendar,const QVector<Resource> &resources,QSet<QString> *restrictedNames=nullptr);
QVector<Allocation> capacityBlockers(const QVector<Allocation> &allocations,const Span &span,double demand,double capacity,const WorkCalendar *control=nullptr);
ResourceSlot earliestResourceSlot(const WorkCalendar &calendar,const Activity &task,QDateTime logicalStart,
    const QVector<Resource> &resources,const Allocations &allocations,const ScheduleOptions &options);
}
