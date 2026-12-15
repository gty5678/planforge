#include "planforge/application.h"
#include <algorithm>

namespace pf {
ScheduleModel SchedulingService::loadModel(const ProjectSettings &p) {
    database_.syncProcessTemplateDependencies();database_.syncWorkTemplateDependencies();
    auto tasks=database_.tasks();
    for(auto &task:tasks){
        for(const auto &r:std::as_const(task.resources))task.requirements.append(r.requirement());
        task.resources.clear();
    }
    auto key=[](const Activity &task){return std::tuple(!task.previousDates,task.previousDates?task.previousDates->start:QDateTime(),task.sortOrder,task.id);};
    std::sort(tasks.begin(),tasks.end(),[&](const auto &a,const auto &b){return key(a)<key(b);});
    const auto calendar=p.calendar(database_.calendarExceptionMap());
    return {tasks,database_.dependencies(),civil(p.projectStart,calendar.sessions.first().first),calendar,database_.resources(),database_.siteConditions()};
}
SavedSchedule SchedulingService::recalculate(std::optional<ProjectSettings> settings,const std::atomic_bool *cancel) {
    const auto p=settings.value_or(database_.projectSettings());
    auto model=loadModel(p);
    const auto &tasks=model.tasks;
    const auto digest=database_.inputDigest(p);
    auto options=p.scheduleOptions();options.cancelRequested=cancel;
    auto result=SchedulingEngine::calculate(model,options);
    if(!result.publishable())
        return {0,std::move(result)};
    result.inputDigest=digest;
    QMap<int,StoredScheduleResult> stored;
    for(const auto &task:tasks){
        stored[task.id].executionStatus=task.execution.status;
        if(result.remainingMinutes.contains(task.id))stored[task.id].forecastMinutes=result.remainingMinutes.value(task.id);
    }
    for(auto it=result.dates.cbegin();it!=result.dates.cend();++it)stored[it.key()].dates=it.value();
    for(auto it=result.reasons.cbegin();it!=result.reasons.cend();++it)stored[it.key()].reason=it.value();
    for(auto it=result.crewAssignments.cbegin();it!=result.crewAssignments.cend();++it)stored[it.key()].crewId=it.value();
    for(auto it=result.productiveIntervals.cbegin();it!=result.productiveIntervals.cend();++it)stored[it.key()].productiveIntervals=it.value();
    // Calculation must finish successfully before the current-version transaction.
    if(cancel && cancel->load()){result={};result.status=ScheduleStatus::Cancelled;result.termination="cancelled";return {0,std::move(result)};}
    auto run=database_.saveSchedule(stored,{},p.statusDate.isValid()?p.statusDate.toString(Qt::ISODate):QStringLiteral(""),token(p.optimizationGoal),&result);
    return {run,std::move(result)};
}
}
