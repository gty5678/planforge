#include "planforge/scheduler.h"
#include "planforge/resource_allocation.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace {
using namespace pf;
using Edges=QMap<int,QVector<int>>;
bool reachable(const Edges &edges,int start,int target) {
    QVector<int> pending{start}; QSet<int> visited;
    while (!pending.isEmpty()) {
        int id=pending.takeLast(); if (id==target) return true;
        if (visited.contains(id)) continue;
        visited.insert(id); pending+=edges.value(id);
    }
    return false;
}
QString joined(const QSet<QString> &values) {
    auto list=values.values(); std::sort(list.begin(),list.end()); return list.join(QStringLiteral("、"));
}
void validateResource(const Resource &r) {
    token(r.type);
    if (!std::isfinite(r.capacity) || !std::isfinite(r.demand) || r.capacity<0 || r.demand<0)
        throw std::invalid_argument("资源容量或需求无效");
    for (auto it=r.dailyCapacity.cbegin();it!=r.dailyCapacity.cend();++it) {
        if (r.type!=ResourceType::Crew || !it.key().isValid() || it.value()<=0)
            throw std::invalid_argument("班组每日容量无效");
    }
}
struct History {Span dates; QSet<int> workfaces; std::optional<int> parent;};
struct Choice {ResourceSlot slot; int rank=0; double idle=0; int crewId=-1; QVector<Resource> resources;};
ScheduleResult calculateBase(const QVector<Activity> &tasks,const QVector<Dependency> &dependencies,QDateTime projectStart,
    const WorkCalendar &calendar,const std::optional<QVector<Resource>> &availableResources,const ScheduleOptions &options,bool groupContinuity=true) {
    if (tasks.isEmpty()) return {};
    calendar.validate();
    if (!projectStart.isValid()) throw std::invalid_argument("无效项目起点");
    QMap<int,Activity> byId; Edges children;QSet<int> summaries;
    for(const auto &task:tasks)if(task.parentId)summaries.insert(*task.parentId);
    for (const auto &task:tasks) {
        token(task.type); token(task.calendar); token(task.eventStatus);
        if (byId.contains(task.id)) throw std::invalid_argument("重复任务编号");
        // An all-event summary has a zero aggregate duration; it consumes no time itself.
        if (task.durationMinutes<0 || (task.durationMinutes==0 && task.type!=ActivityType::Milestone && !summaries.contains(task.id)) || (task.type==ActivityType::Milestone && task.durationMinutes!=0)) throw std::invalid_argument("任务工期无效");
        for (const auto &r:task.resources) validateResource(r);
        byId[task.id]=task;
        if (task.parentId) children[*task.parentId].append(task.id);
    }
    QSet<int> leaves;
    for (const auto &task:tasks) {
        if (!children.contains(task.id)) leaves.insert(task.id);
        QSet<int> ancestors{task.id}; auto parent=task.parentId;
        while (parent) {
            if (!byId.contains(*parent)) throw std::invalid_argument("父任务不存在");
            if (ancestors.contains(*parent)) throw std::invalid_argument("任务层级成环");
            ancestors.insert(*parent); parent=byId[*parent].parentId;
        }
    }
    QVector<Resource> pool=availableResources.value_or(QVector<Resource>{});
    if (!availableResources) {
        QSet<int> seen;
        for (const auto &task:tasks) for (const auto &r:taskResources(task)) if (!seen.contains(r.id)) {seen.insert(r.id); pool.append(r);}
    }
    QMap<int,Resource> resourcesById;
    for (const auto &r:pool) {validateResource(r); resourcesById[r.id]=r;}
    const bool preserve=options.optimizationGoal==OptimizationGoal::Stable && options.resourceLevelingMode==ResourceLevelingMode::Delay;
    QMap<int,QVector<Dependency>> incoming; Edges outgoing,stableIncoming,availabilityIncoming;
    QMap<int,int> indegree; for (int id:leaves) indegree[id]=0;
    QSet<QPair<int,int>> relationPairs,availabilityPairs,stablePairs;
    for (const auto &d:dependencies) {
        token(d.calendar);
        if (!leaves.contains(d.predecessor) || !leaves.contains(d.successor)) throw std::invalid_argument("汇总任务不能参与任务关系，请只连接最末级任务");
        if (!std::isfinite(d.lagDays) || d.lagDays < 0)
            throw std::invalid_argument("关系间隔必须非负");
        incoming[d.successor].append(d); outgoing[d.predecessor].append(d.successor); ++indegree[d.successor]; relationPairs.insert({d.predecessor,d.successor});
    }
    auto leafOrder=leaves.values(); std::sort(leafOrder.begin(),leafOrder.end());
    for (int id:leafOrder) for (const auto &r:taskResources(byId[id])) if (r.activationEventId) {
        int activation=*r.activationEventId; auto pair=qMakePair(activation,id);
        if (!leaves.contains(activation) || activation==id || availabilityPairs.contains(pair)) continue;
        // The gate constrains the start even when a process relation already orders the pair.
        availabilityPairs.insert(pair); availabilityIncoming[id].append(activation);
        if (!relationPairs.contains(pair) && !reachable(outgoing,id,activation)) {
            outgoing[activation].append(id); ++indegree[id];
        }
    }
    QMap<int,QVector<std::tuple<QDateTime,QDateTime,int>>> priorResourceTasks;
    QMap<int,int> priorCrew;
    for (int id:leafOrder) {
        const auto &task=byId[id]; if (!task.previousDates) continue;
        QSet<int> resourceIds;
        if (preserve) for (const auto &r:taskResources(task)) if (r.capacity<=1 && r.demand>0) resourceIds.insert(r.id);
        if (task.needsSharedCrew() && task.previousCrewId && resourcesById.contains(*task.previousCrewId)) {
            const auto &crew=resourcesById[*task.previousCrewId];
            if (crew.type==ResourceType::Crew && crew.enabled && crew.skills.contains(task.trade)) {
                priorCrew[id]=crew.id;
                if (preserve && crew.capacity<=1 && crew.dailyCapacity.isEmpty()) resourceIds.insert(crew.id);
            }
        }
        for (int resource:resourceIds) priorResourceTasks[resource].append({task.previousDates->start,task.previousDates->finish,id});
    }
    for (auto list:priorResourceTasks) {
        std::sort(list.begin(),list.end());
        for (qsizetype i=1;i<list.size();++i) {
            int pred=std::get<2>(list[i-1]),succ=std::get<2>(list[i]); auto pair=qMakePair(pred,succ);
            if (pred==succ || relationPairs.contains(pair) || stablePairs.contains(pair) || reachable(outgoing,succ,pred)) continue;
            stablePairs.insert(pair); stableIncoming[succ].append(pred); outgoing[pred].append(succ); ++indegree[succ];
        }
    }
    auto priority=[&](int id){const auto &t=byId[id];return std::tuple(-t.priority,t.sortOrder,id);};
    QVector<int> queue,order; std::optional<int> activeGroup;
    for (auto it=indegree.cbegin();it!=indegree.cend();++it) if (it.value()==0) queue.append(it.key());
    while (!queue.isEmpty()) {
        auto queueKey=[&](int id){const auto &t=byId[id]; bool continues=options.optimizationGoal==OptimizationGoal::Continuity && groupContinuity && activeGroup && t.needsSharedCrew() && t.parentId && t.parentId==activeGroup; return std::tuple(continues?0:1,priority(id));};
        std::sort(queue.begin(),queue.end(),[&](int a,int b){return queueKey(a)<queueKey(b);});
        int id=queue.takeFirst(); order.append(id);
        if (options.optimizationGoal==OptimizationGoal::Continuity && groupContinuity && byId[id].needsSharedCrew() && byId[id].parentId) activeGroup=byId[id].parentId;
        for (int succ:outgoing[id]) if (--indegree[succ]==0) queue.append(succ);
    }
    if (order.size()!=leaves.size()) throw std::invalid_argument("任务关系中存在循环");
    auto baseline=calendar.nextWorkTime(projectStart);
    QDateTime statusFloor;
    if (options.statusDate.isValid()) {statusFloor=calendar.nextWorkTime(civil(options.statusDate,calendar.sessions.first().first));baseline=std::max(baseline,statusFloor);}
    ScheduleResult result; Allocations allocations; QMap<int,QVector<History>> history; QSet<int> frozen;
    auto record=[&](int id,const Span &dates,const QVector<Resource> &resources,int crewId,const std::optional<QVector<Span>> &productive=std::nullopt) {
        result.dates[id]=dates; QSet<int> workfaces;
        if(productive)result.productiveIntervals[id]=*productive;
        for (const auto &r:resources) {
            allocations[r.id].append({dates.start,dates.finish,r.demand,id,productive.value_or(QVector<Span>{})});
            if (r.type==ResourceType::Workface) workfaces.insert(r.id);
        }
        if (crewId>=0) {result.crewAssignments[id]=crewId;history[crewId].append({dates,workfaces,byId[id].parentId});}
    };
    if (statusFloor.isValid()) for (int id:leafOrder) {
        const auto &task=byId[id];
        if (!task.previousDates || task.previousDates->start>=statusFloor || task.type==ActivityType::Milestone) continue;
        frozen.insert(id); QVector<Resource> fixed;
        for (const auto &r:taskResources(task)) if (r.type!=ResourceType::Crew) fixed.append(r);
        int crewId=priorCrew.value(id,-1); if (crewId>=0) fixed.append(resourcesById[crewId]);
        record(id,*task.previousDates,fixed,crewId,task.previousProductiveIntervals); result.reasons[id]=QStringLiteral("排程基准日前任务保持原时间");
    }
    for (int id:order) {
        if (frozen.contains(id)) continue;
        const auto &task=byId[id];
        if (task.type==ActivityType::Milestone) {
            if (task.eventStatus==EventStatus::Pending) {result.reasons[id]=QStringLiteral("外部事件尚未发生");continue;}
            if (task.eventStatus==EventStatus::Planned || task.eventStatus==EventStatus::Occurred) {
                if (!task.eventTime.isValid()) {result.reasons[id]=QStringLiteral("事件尚未填写发生时间");continue;}
                result.dates[id]={task.eventTime,task.eventTime};
                result.reasons[id]=task.eventStatus==EventStatus::Occurred?QStringLiteral("按实际发生时间记录"):QStringLiteral("按预计发生时间安排");continue;
            }
        }
        QStringList disabled;
        for (const auto &r:task.resources) if (r.type==ResourceType::Access && r.pathSegmentId && !r.enabled) disabled.append(r.name);
        if (!disabled.isEmpty()) {result.reasons[id]=QStringLiteral("所需作业面或路径已停用：")+disabled.join(QStringLiteral("、"));continue;}
        QVector<int> unavailable;
        for (const auto &d:incoming[id]) if (!result.dates.contains(d.predecessor)) unavailable.append(d.predecessor);
        for (int pred:stableIncoming[id]+availabilityIncoming[id]) if (!result.dates.contains(pred)) unavailable.append(pred);
        if (!unavailable.isEmpty()) {
            bool event=false;QStringList names;
            for (int pred:unavailable) {event|=byId[pred].type==ActivityType::Milestone;names.append(byId[pred].name);}
            result.reasons[id]=event?QStringLiteral("等待前置事件：")+names.join(QStringLiteral("、")):QStringLiteral("前置任务尚未具备排程条件");continue;
        }
        QVector<QDateTime> constraints;
        if (statusFloor.isValid()) constraints.append(statusFloor);
        if (task.earliestStart.isValid()) constraints.append(calendar.nextWorkTime(task.earliestStart));
        else if (incoming[id].isEmpty() && stableIncoming[id].isEmpty()) constraints.append(baseline);
        for (const auto &d:incoming[id]) {
            auto event=result.dates[d.predecessor].finish;
            event=d.calendar==LagCalendar::Workday?calendar.addMilliseconds(event,qRound64(d.lagDays*calendar.dailyMinutes()*60000)):event.addMSecs(qRound64(d.lagDays*86400000));
            constraints.append(usesWorkCalendar(task,calendar)?calendar.nextWorkTime(event):event);
        }
        for (int pred:stableIncoming[id]) constraints.append(usesWorkCalendar(task,calendar)?calendar.nextWorkTime(result.dates[pred].finish):result.dates[pred].finish);
        for (int pred:availabilityIncoming[id]) constraints.append(calendar.nextWorkTime(result.dates[pred].finish));
        const auto selectedResources=taskResources(task);
        for (const auto &r:selectedResources) if (r.availableFrom.isValid()) constraints.append(calendar.nextWorkTime(civil(r.availableFrom,calendar.sessions.first().first)));
        auto logicalStart=constraints.isEmpty()?baseline:*std::max_element(constraints.begin(),constraints.end());
        QVector<Resource> fixed; QSet<int> workfaces,predecessorCrews;
        for (const auto &r:selectedResources) if (r.type!=ResourceType::Crew) {fixed.append(r);if(r.type==ResourceType::Workface) workfaces.insert(r.id);}
        for (const auto &d:incoming[id]) if (result.crewAssignments.contains(d.predecessor) && byId[d.predecessor].trade==task.trade) predecessorCrews.insert(result.crewAssignments[d.predecessor]);
        QVector<std::optional<Resource>> candidates{std::nullopt};
        if (task.needsSharedCrew()) {
            candidates.clear();
            if (options.optimizationGoal==OptimizationGoal::Stable && priorCrew.contains(id)) candidates.append(resourcesById[priorCrew[id]]);
            else for (const auto &r:pool) if (r.type==ResourceType::Crew && r.enabled && r.skills.contains(task.trade)) candidates.append(r);
            if (candidates.isEmpty()) {result.reasons[id]=QStringLiteral("没有具备“")+task.trade+QStringLiteral("”能力的可用班组，暂不排程");continue;}
        }
        QVector<Choice> choices;
        QSet<QString> capacityExceeded;
        for (const auto &crew:candidates) {
            Choice choice;choice.resources=fixed;
            if (crew) {choice.resources.append(*crew);choice.crewId=crew->id;}
            choice.slot=earliestResourceSlot(calendar,task,logicalStart,choice.resources,allocations,options);
            if (!choice.slot.capacityExceeded.isEmpty()) {
                capacityExceeded.unite(choice.slot.capacityExceeded);
                continue;
            }
            QVector<QDateTime> latest;
            for (const auto &r:choice.resources) {
                if (r.availableUntil.isValid()) latest.append(civil(r.availableUntil,QTime(23,59,59,999)));
                if (r.deactivationEventId) {
                    int event=*r.deactivationEventId;
                    if (byId.contains(event) && byId[event].eventTime.isValid()) latest.append(byId[event].eventTime);
                    else if (result.dates.contains(event)) latest.append(result.dates[event].start);
                }
            }
            if (!latest.isEmpty() && choice.slot.dates.finish>*std::min_element(latest.begin(),latest.end())) continue;
            if (crew) {
                const History *last=nullptr;
                for (const auto &entry:history[crew->id]) if (entry.dates.finish<=choice.slot.dates.start && (!last || entry.dates.finish>last->dates.finish)) last=&entry;
                if (predecessorCrews.contains(crew->id)) choice.rank=0;
                else if (last && !(workfaces & last->workfaces).isEmpty()) choice.rank=1;
                else if (last && task.parentId && task.parentId==last->parent) choice.rank=2;
                else choice.rank=3;
                choice.idle=last?last->dates.finish.secsTo(choice.slot.dates.start):std::numeric_limits<double>::infinity();
            }
            choices.append(choice);
        }
        if (choices.isEmpty()) {
            result.reasons[id]=capacityExceeded.isEmpty()
                ?QStringLiteral("所需作业面或路径已停用，任务无法排入其有效期")
                :QStringLiteral("资源需求超过容量：")+joined(capacityExceeded);
            continue;
        }
        auto key=[&](const Choice &c){return std::tuple(options.optimizationGoal==OptimizationGoal::Continuity && c.rank!=0,c.slot.dates.start,c.slot.dates.finish,c.rank,c.idle,c.crewId);};
        const auto &choice=*std::min_element(choices.begin(),choices.end(),[&](const Choice &a,const Choice &b){return key(a)<key(b);});
        record(id,choice.slot.dates,choice.resources,choice.crewId,choice.slot.productiveIntervals);
        QStringList reasons;
        if (choice.crewId>=0) {QString name;for(const auto &r:choice.resources) if(r.id==choice.crewId)name=r.name;reasons.append(QStringLiteral("系统分配班组：")+name);}
        if (!choice.slot.calendarDelayed.isEmpty()) reasons.append(QStringLiteral("受资源日历影响：")+joined(choice.slot.calendarDelayed));
        if (!stableIncoming[id].isEmpty()) reasons.append(QStringLiteral("沿用上次资源排程顺序"));
        if (!choice.slot.overloaded.isEmpty()) reasons.append(QStringLiteral("允许资源超负荷：")+joined(choice.slot.overloaded));
        if (!choice.slot.delayed.isEmpty()) reasons.append(QStringLiteral("等待资源可用：")+joined(choice.slot.delayed));
        if (reasons.isEmpty()) {
            if (!incoming[id].isEmpty()) {
                const QMap<QString,QString> categories{{"process","工艺"},{"material","材料"},{"drawing","图纸"},{"inspection","验收"},{"handover","移交"},{"legal","手续/法规"},{"logistics","物流"}};
                QSet<QString> names;for (const auto &d:incoming[id]) names.insert(categories.value(d.category,QStringLiteral("其他")));
                reasons.append(QStringLiteral("由")+joined(names)+QStringLiteral("约束控制"));
            } else reasons.append(task.earliestStart.isValid()?QStringLiteral("由最早开始日期控制"):QStringLiteral("按计划起始日期安排"));
        }
        result.reasons[id]=reasons.join(QStringLiteral("；"));
    }
    std::function<bool(int)> summarize=[&](int id) {
        if (result.dates.contains(id)) return true;
        if (leaves.contains(id)) return false;
        Span span; bool complete=true;
        for (int child:children[id]) {
            if (!summarize(child)) {complete=false;continue;}
            auto dates=result.dates[child];
            if (!span.start.isValid() || dates.start<span.start) span.start=dates.start;
            if (!span.finish.isValid() || dates.finish>span.finish) span.finish=dates.finish;
        }
        if (!complete || !span.start.isValid()) {result.reasons[id]=QStringLiteral("下级任务尚未全部具备排程条件");return false;}
        result.dates[id]=span;return true;
    };
    for (const auto &task:tasks) summarize(task.id);
    for (const auto &task:tasks) if (!result.dates.contains(task.id)) {
        result.pending[task.id]=result.reasons.value(task.id);
        if (leaves.contains(task.id)) result.pendingTaskIds.insert(task.id);
    }
    return result;
}
QDateTime projectFinish(const ScheduleResult &result) {
    QDateTime finish;
    for (const auto &span:result.dates) if (!finish.isValid() || span.finish>finish) finish=span.finish;
    return finish;
}
struct SwitchCount {int total=0;QMap<QPair<int,int>,int> transitions;};
SwitchCount groupSwitchCount(const ScheduleResult &result,const QMap<int,Activity> &tasks) {
    QMap<int,QVector<QPair<QDateTime,int>>> timelines;
    for (auto it=result.crewAssignments.cbegin();it!=result.crewAssignments.cend();++it) {
        if (!result.dates.contains(it.key())) continue;
        const auto &task=tasks[it.key()];
        timelines[it.value()].append({result.dates[it.key()].start,task.parentId.value_or(it.key())});
    }
    SwitchCount count;
    for (auto timeline:timelines) {
        std::sort(timeline.begin(),timeline.end());
        for (qsizetype i=1;i<timeline.size();++i) {
            int previous=timeline[i-1].second,current=timeline[i].second;
            if (previous==current) continue;
            ++count.total; ++count.transitions[qMakePair(std::min(previous,current),std::max(previous,current))];
        }
    }
    return count;
}
ScheduleResult calculateOptimized(const QVector<Activity> &tasks,const QVector<Dependency> &dependencies,QDateTime projectStart,
    const WorkCalendar &calendar,const std::optional<QVector<Resource>> &resources,const ScheduleOptions &options,
    bool compare=true,bool groupContinuity=true,int rounds=3) {
    auto result=calculateBase(tasks,dependencies,projectStart,calendar,resources,options,groupContinuity);
    if (!compare) return result;
    if (options.optimizationGoal==OptimizationGoal::Earliest) {
        for (auto goal:{OptimizationGoal::Continuity,OptimizationGoal::Stable}) {
            auto alternativeOptions=options;alternativeOptions.optimizationGoal=goal;
            auto candidate=calculateOptimized(tasks,dependencies,projectStart,calendar,resources,alternativeOptions,false);
            const auto &pending=candidate.pendingTaskIds;
            if (!result.pendingTaskIds.contains(pending)) continue;
            if (pending.size()<result.pendingTaskIds.size() || projectFinish(candidate)<projectFinish(result))
                result=std::move(candidate);
        }
        return result;
    }
    if (result.dates.isEmpty() || options.optimizationGoal!=OptimizationGoal::Continuity || !groupContinuity || rounds<=0) return result;
    QMap<int,Activity> byId;Edges children;QSet<int> leaves;
    for (const auto &task:tasks) {byId[task.id]=task;if(task.parentId)children[*task.parentId].append(task.id);}
    for (const auto &task:tasks) if (!children.contains(task.id)) leaves.insert(task.id);
    auto quality=[&](const ScheduleResult &candidate){return qMakePair(groupSwitchCount(candidate,byId).total,projectFinish(candidate));};
    auto alternative=calculateOptimized(tasks,dependencies,projectStart,calendar,resources,options,false,false);
    if (alternative.dates.keys()==result.dates.keys() && quality(alternative)<quality(result)) result=alternative;
    QMap<QPair<int,int>,int> relationGroupCounts;
    for (const auto &d:dependencies) {
        const auto &a=byId[d.predecessor];const auto &b=byId[d.successor];
        if (a.independentCrew || b.independentCrew) continue;
        if (!a.parentId || !b.parentId || a.parentId==b.parentId || a.trade!=b.trade) continue;
        ++relationGroupCounts[{*a.parentId,*b.parentId}];
    }
    const auto switches=groupSwitchCount(result,byId);
    for (auto it=switches.transitions.cbegin();it!=switches.transitions.cend();++it) {
        int left=it.key().first,right=it.key().second;
        if (it.value()<2 || !children.contains(left) || !children.contains(right)) continue;
        if (!relationGroupCounts.contains({left,right})) relationGroupCounts[{left,right}]=0;
        if (!relationGroupCounts.contains({right,left})) relationGroupCounts[{right,left}]=0;
    }
    QVector<std::tuple<int,int,int,int>> scores;
    for (auto it=relationGroupCounts.cbegin();it!=relationGroupCounts.cend();++it) {
        int a=it.key().first,b=it.key().second;
        int transitions=switches.transitions.value({std::min(a,b),std::max(a,b)});
        if ((it.value()>=2 || transitions>=2) && transitions>0) scores.append({transitions,it.value(),a,b});
    }
    std::sort(scores.begin(),scores.end(),std::greater<>());
    if (scores.size()>8) scores.resize(8);
    QSet<QPair<int,int>> dependencyPairs;Edges outgoing;
    for (const auto &d:dependencies) {dependencyPairs.insert({d.predecessor,d.successor});outgoing[d.predecessor].append(d.successor);}
    std::optional<QPair<int,int>> selectedEdge;QVector<Dependency> selectedBarriers;
    auto bestQuality=quality(result);
    for (const auto &[transitionCount,relationCount,predecessorGroup,successorGroup]:scores) {
        Q_UNUSED(transitionCount);Q_UNUSED(relationCount);
        QVector<int> before,after;
        for (int id:children[predecessorGroup]) if (leaves.contains(id) && !byId[id].independentCrew) before.append(id);
        for (int id:children[successorGroup]) if (leaves.contains(id) && !byId[id].independentCrew) after.append(id);
        if (before.isEmpty() || after.isEmpty()) continue;
        bool cycle=false;
        for (int a:before) for (int b:after) if (reachable(outgoing,b,a)) cycle=true;
        if (cycle) continue;
        QVector<Dependency> barriers;
        for (int a:before) for (int b:after) if (!dependencyPairs.contains({a,b})) barriers.append({a,b});
        if (barriers.isEmpty()) continue;
        auto candidate=calculateOptimized(tasks,dependencies+barriers,projectStart,calendar,resources,options,false,false);
        if (candidate.dates.keys()!=result.dates.keys()) continue;
        auto candidateQuality=quality(candidate);
        if (candidateQuality<bestQuality) {
            result=candidate;bestQuality=candidateQuality;selectedEdge=qMakePair(predecessorGroup,successorGroup);selectedBarriers=barriers;
        }
    }
    if (selectedEdge) {
        if (rounds>1) {
            auto refined=calculateOptimized(tasks,dependencies+selectedBarriers,projectStart,calendar,resources,options,true,true,rounds-1);
            if (refined.dates.keys()==result.dates.keys() && quality(refined)<=bestQuality) result=refined;
        }
        for (int group:{selectedEdge->first,selectedEdge->second}) for (int id:children[group]) {
            if (!leaves.contains(id) || byId[id].independentCrew) continue;
            auto &reason=result.reasons[id];if (!reason.isEmpty()) reason+=QStringLiteral("；");reason+=QStringLiteral("按同一任务组连续施工优化");
        }
    }
    for (auto it=result.pending.begin();it!=result.pending.end();++it) it.value()=result.reasons.value(it.key());
    return result;
}
}
namespace pf {
ScheduleResult SchedulingEngine::calculate(const ScheduleModel &model,const ScheduleOptions &options) {
    return calculate(model.tasks,model.dependencies,model.projectStart,model.calendar,model.availableResources,options);
}
ScheduleResult SchedulingEngine::calculate(const QVector<Activity> &tasks,const QVector<Dependency> &dependencies,
    QDateTime projectStart,const WorkCalendar &calendar,const std::optional<QVector<Resource>> &resources,const ScheduleOptions &options) {
    token(options.optimizationGoal);token(options.resourceLevelingMode);
    return calculateOptimized(tasks,dependencies,projectStart,calendar,resources,options);
}
}
