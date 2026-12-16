#include "gantt_widget.h"
#include "network_widget.h"
#include "planforge/resource_allocation.h"
void GanttWidget::setData(const ChartProject &project){ChartData prepared;prepared.setProject(project);setPreparedData(prepared);}
void NetworkWidget::setData(const ChartProject &project) {
    ChartData prepared;prepared.setProject(project);setPreparedData(prepared);
}
void ChartData::setProject(const ChartProject &value) {
    indexProject(value);
    auto limit=value.effectiveCalendar?value.dailyLimit:std::optional<double>(value.settings.crewMaxDailyHours);
    auto crewCalendar=limit?calendar.limitedDailyHours(std::min(*limit,calendar.dailyMinutes()/60.0)):calendar;QMap<int,pf::Resource> crews;
    if(value.schedule.termination.isEmpty())for(const auto &task:value.tasks)if(task.assignedCrew)crews[task.assignedCrew->id]=*task.assignedCrew;
    for(const auto &crew:crews)for(const auto &interval:pf::crewPlannedWorkIntervals(value.tasks,value.schedule,crew,crewCalendar,value.settings.crewMaxConsecutiveDays))productiveIntervals[interval.taskId].append(interval.dates);
    for(const auto &task:value.tasks) {
        if(!value.schedule.dates.contains(task.id))continue;auto span=value.schedule.dates[task.id];
        if(value.effectiveCalendar && task.execution.status==pf::ExecutionStatus::Completed &&
           !task.execution.actualWorkIntervals.isEmpty())productiveIntervals[task.id]=task.execution.actualWorkIntervals;
        else if(value.schedule.actuals.value(task.id).status==pf::ExecutionStatus::Completed)productiveIntervals[task.id]={span};
        else if(children_.contains(task.id) || span.start==span.finish)productiveIntervals[task.id]={span};
        else if(value.schedule.productiveIntervals.contains(task.id))productiveIntervals[task.id]=value.schedule.productiveIntervals[task.id];
        else if(!value.schedule.termination.isEmpty())productiveIntervals[task.id]={span};
        else if(!pf::usesWorkCalendar(task,calendar))productiveIntervals[task.id]={span};
        else if(productiveIntervals.value(task.id).isEmpty())productiveIntervals[task.id]=pf::resourceCalendar(calendar,pf::taskResources(task)).intervals(span.start,span.finish);
    }
    critical=pf::criticalPath(value.tasks,value.dependencies,value.schedule,calendar,limit);
}

