#include "planforge/scheduler.h"
#include "planforge/resource_allocation.h"
#include <algorithm>

namespace pf {
QVector<CrewWorkInterval> crewPlannedWorkIntervals(const QVector<Activity> &tasks,const ScheduleResult &schedule,
    const Resource &crew,const WorkCalendar &calendar,int maxConsecutiveDays) {
    QVector<CrewWorkInterval> rows;
    for (const auto &task:tasks) {
        if(schedule.actuals.value(task.id).status==ExecutionStatus::Completed)continue;
        int assigned=schedule.crewAssignments.value(task.id,schedule.termination.isEmpty() && task.assignedCrew?task.assignedCrew->id:-1);
        if (assigned!=crew.id || !schedule.dates.contains(task.id)) continue;
        auto span=schedule.dates[task.id];if(span.finish<=span.start)continue;
        auto resources=taskResources(task);
        auto found=std::find_if(resources.begin(),resources.end(),[&](const auto &r){return r.id==crew.id;});
        if (found==resources.end())resources.append(crew);else *found=crew;
        auto activityCalendar=resourceCalendar(calendar,resources);
        QVector<Span> intervals;
        if(schedule.productiveIntervals.contains(task.id)) {
            intervals=schedule.productiveIntervals[task.id];
            if(!usesWorkCalendar(task,activityCalendar)){QVector<Span> days;for(auto part:intervals){auto cursor=part.start;while(cursor<part.finish){auto finish=std::min(part.finish,civil(cursor.date().addDays(1),QTime(0,0)));days.append({cursor,finish});cursor=finish;}}intervals=days;}
        }
        else if (usesWorkCalendar(task,activityCalendar))intervals=activityCalendar.intervals(span.start,span.finish);
        else {
            auto cursor=span.start;
            while(cursor<span.finish) {
                auto finish=std::min(span.finish,civil(cursor.date().addDays(1),QTime(0,0)));
                intervals.append({cursor,finish});cursor=finish;
            }
        }
        QStringList locations;
        for(const auto &r:resources)if((r.type==ResourceType::Workface || r.type==ResourceType::Access) && !r.name.isEmpty())locations.append(r.name);
        for(const auto &interval:intervals)rows.append({task.id,task.name,task.type,locations.join(QStringLiteral("、")),interval,interval.start.msecsTo(interval.finish)/3600000.0});
    }
    if(maxConsecutiveDays>0) {
        QSet<QDate> dates,blocked;
        for(const auto &row:rows)dates.insert(row.dates.start.date());
        auto sorted=dates.values();std::sort(sorted.begin(),sorted.end());
        int streak=0;QDate previous;
        for(auto date:sorted) {
            int next=previous.isValid() && date==previous.addDays(1)?streak+1:1;
            if(next>maxConsecutiveDays){blocked.insert(date);streak=0;continue;}
            streak=next;previous=date;
        }
        // Only infer rest days for legacy results without a recorded work ledger.
        rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const auto &row){return !schedule.productiveIntervals.contains(row.taskId) && blocked.contains(row.dates.start.date());}),rows.end());
    }
    std::sort(rows.begin(),rows.end(),[](const auto &a,const auto &b){return std::tuple(a.dates.start,a.dates.finish,a.taskId)<std::tuple(b.dates.start,b.dates.finish,b.taskId);});
    return rows;
}
}
