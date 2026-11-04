#include "planforge/application.h"
#include <algorithm>

namespace pf {
SavedSchedule SchedulingService::recalculate(std::optional<ProjectSettings> settings) {
    const auto p=settings.value_or(database_.projectSettings());
    database_.syncProcessTemplateDependencies();database_.syncWorkTemplateDependencies();
    auto tasks=database_.tasks();
    auto key=[](const Activity &task){return std::tuple(!task.previousDates,task.previousDates?task.previousDates->start:QDateTime(),task.sortOrder,task.id);};
    std::sort(tasks.begin(),tasks.end(),[&](const auto &a,const auto &b){return key(a)<key(b);});
    const auto calendar=p.calendar(database_.calendarExceptionMap());
    auto result=SchedulingEngine::calculate(ScheduleModel{tasks,database_.dependencies(),civil(p.projectStart,calendar.sessions.first().first),calendar,database_.resources()},p.scheduleOptions());
    QMap<int,StoredScheduleResult> stored;
    for(auto it=result.dates.cbegin();it!=result.dates.cend();++it)stored[it.key()].dates=it.value();
    for(auto it=result.reasons.cbegin();it!=result.reasons.cend();++it)stored[it.key()].reason=it.value();
    for(auto it=result.crewAssignments.cbegin();it!=result.crewAssignments.cend();++it)stored[it.key()].crewId=it.value();
    for(auto it=result.productiveIntervals.cbegin();it!=result.productiveIntervals.cend();++it)stored[it.key()].productiveIntervals=it.value();
    // Calculation must finish successfully before the current-version transaction.
    auto run=database_.saveSchedule(stored,{},p.statusDate.isValid()?p.statusDate.toString(Qt::ISODate):QString(),token(p.optimizationGoal));
    return {run,std::move(result)};
}
}
