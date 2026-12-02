#include "chart_data.h"
#include "planforge/resource_allocation.h"
#include <algorithm>
#include <functional>
#include <stdexcept>

void ChartData::setProject(const ChartProject &value) {
    project=value;calendar=value.settings.calendar(value.calendarExceptions);tasks.clear();children_.clear();trades_.clear();descendantCounts_.clear();productiveIntervals.clear();
    for(const auto &task:value.tasks){tasks[task.id]=task;children_[task.parentId].append(task.id);}
    for(auto &list:children_) {
        const bool manual=std::any_of(list.cbegin(),list.cend(),[&](int id){return tasks[id].manualOrder;});
        auto key=[&](int id){
            const auto start=manual?QDateTime():value.schedule.dates.value(id).start;
            return std::tuple(manual || !value.schedule.dates.contains(id),start,tasks[id].sortOrder,id);
        };
        std::sort(list.begin(),list.end(),[&](int a,int b){return key(a)<key(b);});
    }
    QSet<int> visiting;
    std::function<void(int)> collect=[&](int id){
        if(trades_.contains(id))return;if(visiting.contains(id))throw std::invalid_argument("图表任务层级成环");visiting.insert(id);QSet<QString> trades;int descendants=0;
        for(int child:children_.value(id)){collect(child);trades.unite(trades_[child]);descendants+=1+descendantCounts_[child];}
        if(trades.isEmpty()){auto trade=tasks[id].trade.trimmed();trades.insert(trade.isEmpty()?QStringLiteral("杂工"):trade);}
        trades_[id]=trades;descendantCounts_[id]=descendants;visiting.remove(id);
    };
    for(const auto &task:value.tasks)collect(task.id);
    auto crewCalendar=calendar.limitedDailyHours(std::min(value.settings.crewMaxDailyHours,calendar.dailyMinutes()/60.0));QMap<int,pf::Resource> crews;
    for(const auto &task:value.tasks)if(task.assignedCrew)crews[task.assignedCrew->id]=*task.assignedCrew;
    for(const auto &crew:crews)for(const auto &interval:pf::crewActualWorkIntervals(value.tasks,value.schedule,crew,crewCalendar,value.settings.crewMaxConsecutiveDays))productiveIntervals[interval.taskId].append(interval.dates);
    for(const auto &task:value.tasks) {
        if(!value.schedule.dates.contains(task.id))continue;auto span=value.schedule.dates[task.id];
        if(children_.contains(task.id) || !pf::usesWorkCalendar(task,calendar) || span.start==span.finish)productiveIntervals[task.id]={span};
        else if(value.schedule.productiveIntervals.contains(task.id))productiveIntervals[task.id]=value.schedule.productiveIntervals[task.id];
        else if(productiveIntervals.value(task.id).isEmpty())productiveIntervals[task.id]=pf::resourceCalendar(calendar,pf::taskResources(task)).intervals(span.start,span.finish);
    }
    critical=pf::criticalPath(value.tasks,value.dependencies,value.schedule,calendar,value.settings.crewMaxDailyHours);
}
QVector<ChartRow> ChartData::rows(const QSet<int> &collapsed,std::optional<int> maxDepth,const QSet<int> &expanded) const {
    QVector<ChartRow> result;
    std::function<void(std::optional<int>,int)> visit=[&](std::optional<int> parent,int depth){for(int id:children_.value(parent)){
        auto trades=trades_.value(id);QColor color("#315B76");if(trades.size()==1)color=QColor(project.tradeColors.value(*trades.cbegin(),QStringLiteral("#607D8B")));
        bool summary=children_.contains(id);result.append({id,depth,summary,color,descendantCounts_.value(id)});
        if(!collapsed.contains(id) && !(maxDepth && depth>=*maxDepth && !expanded.contains(id)))visit(id,depth+1);
    }};visit(std::nullopt,0);return result;
}
QPair<QDate,QDate> ChartData::dateRange(const QVector<int> &ids) const {
    auto first=project.settings.projectStart,last=first.addDays(13);
    for(int id:ids)if(project.schedule.dates.contains(id)){auto span=project.schedule.dates[id];first=std::min(first,span.start.date());last=std::max(last,span.finish.date());}
    return {first.addDays(-1),last.addDays(2)};
}
