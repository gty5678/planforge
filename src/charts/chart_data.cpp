#include "chart_data.h"
#include "planforge/resource_allocation.h"
#include <algorithm>
#include <functional>
#include <stdexcept>
#include <utility>

void ChartData::setProject(const ChartProject &value) {
    project=value;calendar=value.effectiveCalendar?*value.effectiveCalendar:value.settings.calendar(value.calendarExceptions);tasks.clear();children_.clear();trades_.clear();descendantCounts_.clear();productiveIntervals.clear();
    for(const auto &task:value.tasks){tasks[task.id]=task;children_[task.parentId].append(task.id);}
    QSet<int> visiting;
    std::function<void(int)> collect=[&](int id){
        if(trades_.contains(id))return;if(visiting.contains(id))throw std::invalid_argument("图表任务层级成环");visiting.insert(id);QSet<QString> trades;int descendants=0;
        for(int child:children_.value(id)){collect(child);trades.unite(trades_[child]);descendants+=1+descendantCounts_[child];}
        if(trades.isEmpty()){auto trade=tasks[id].trade.trimmed();trades.insert(trade.isEmpty()?QStringLiteral("杂工"):trade);}
        trades_[id]=trades;descendantCounts_[id]=descendants;visiting.remove(id);
    };
    for(const auto &task:value.tasks)collect(task.id);
    orderChildren();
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

void ChartData::orderChildren() {
    const auto &activities = std::as_const(tasks);
    const auto &dates = project.schedule.dates;
    auto branch = [&](int id) {
        QVector<int> path;
        auto task = activities.constFind(id);
        while (task != activities.cend()) {
            path.append(task->id);
            task = task->parentId ? activities.constFind(*task->parentId) : activities.cend();
        }
        return path;
    };
    QHash<int, QSet<int>> predecessors;
    for (const auto &relation : project.dependencies) {
        const auto before = branch(relation.predecessor);
        const auto after = branch(relation.successor);
        auto a = before.crbegin(), b = after.crbegin();
        // A leaf relationship can order the two sibling branches that contain its endpoints.
        while (a != before.crend() && b != after.crend() && *a == *b) {
            ++a;
            ++b;
        }
        if (a == before.crend() || b == after.crend() ||
            activities[*a].parentId != activities[*b].parentId) continue;
        const auto start = dates.value(*a).start;
        if (start.isValid() && start == dates.value(*b).start)
            predecessors[*b].insert(*a);
    }

    for (auto &siblings : children_) {
        const bool manual = std::any_of(siblings.cbegin(), siblings.cend(),
                                       [&](int id) { return activities[id].manualOrder; });
        auto key = [&](int id) {
            const auto start = manual ? QDateTime() : dates.value(id).start;
            return std::tuple(!start.isValid(), start, activities[id].sortOrder, id);
        };
        auto less = [&](int a, int b) { return key(a) < key(b); };
        std::sort(siblings.begin(), siblings.end(), less);

        QVector<int> ordered;
        QSet<int> visited;
        std::function<void(int)> append = [&](int id) {
            // Contracting leaf dependencies to summary rows can produce a cycle.
            if (visited.contains(id)) return;
            visited.insert(id);
            auto required = predecessors.value(id).values();
            std::sort(required.begin(), required.end(), less);
            for (int predecessor : required) append(predecessor);
            ordered.append(id);
        };
        for (int id : std::as_const(siblings)) append(id);
        siblings = std::move(ordered);
    }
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
