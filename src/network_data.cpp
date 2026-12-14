#include "planforge/network_data.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <tuple>

namespace {
bool dated(const pf::ScheduleResult &schedule,int id){return schedule.dates.contains(id) && schedule.dates[id].start.isValid() && schedule.dates[id].finish.isValid();}
void sortTasks(QVector<pf::Activity> &tasks,const pf::ScheduleResult &schedule) {
    auto key=[&](const pf::Activity &task){return std::tuple(schedule.dates[task.id].start,task.sortOrder,task.id);};
    std::sort(tasks.begin(),tasks.end(),[&](const auto &a,const auto &b){return key(a)<key(b);});
}
}
namespace pf {
QVector<Activity> leafScheduledTasks(const QVector<Activity> &tasks,const ScheduleResult &schedule) {
    QSet<int> parents;for(const auto &task:tasks)if(task.parentId)parents.insert(*task.parentId);
    QVector<Activity> result;for(const auto &task:tasks)if(!parents.contains(task.id) && dated(schedule,task.id))result.append(task);
    sortTasks(result,schedule);return result;
}
NetworkData collapsedNetworkData(const QVector<Activity> &tasks,const QVector<Dependency> &dependencies,const ScheduleResult &schedule) {
    QMap<int,Activity> byId;QMap<int,QVector<int>> children;NetworkData result;
    for(const auto &task:tasks){byId[task.id]=task;result.sourceToDisplay[task.id]=task.id;if(task.parentId)children[*task.parentId].append(task.id);}
    QSet<int> summaries;
    for(auto it=children.cbegin();it!=children.cend();++it) {
        if(it->size()<2)continue;bool allLeaves=true;for(int id:it.value())if(children.contains(id))allLeaves=false;
        if(allLeaves && (dated(schedule,it.key()) || schedule.status!=ScheduleStatus::Partial))summaries.insert(it.key());
    }
    for(int summary:summaries)for(int child:children[summary])result.sourceToDisplay[child]=summary;
    QSet<int> display=summaries;
    for(const auto &task:tasks)if(!children.contains(task.id) && (!task.parentId || !summaries.contains(*task.parentId)))display.insert(task.id);
    QSet<int> scheduled;
    for(int id:display){if(!byId.contains(id))throw std::invalid_argument("网络图汇总任务不存在");if(dated(schedule,id)){result.tasks.append(byId[id]);scheduled.insert(id);}}
    sortTasks(result.tasks,schedule);
    QMap<QPair<int,int>,qsizetype> index;
    for(auto relation:dependencies) {
        relation.predecessor=result.sourceToDisplay.value(relation.predecessor,relation.predecessor);
        relation.successor=result.sourceToDisplay.value(relation.successor,relation.successor);
        if(relation.predecessor==relation.successor || !scheduled.contains(relation.predecessor) || !scheduled.contains(relation.successor))continue;
        auto key=qMakePair(relation.predecessor,relation.successor);
        if(index.contains(key)){++result.dependencies[index[key]].collapsedCount;continue;}
        index[key]=result.dependencies.size();result.dependencies.append({relation,1});
    }
    return result;
}
QMap<int,int> assignTimeLanes(const QVector<Activity> &tasks,const ScheduleResult &schedule,double clearanceDays) {
    if(!std::isfinite(clearanceDays))throw std::invalid_argument("网络图避让距离无效");
    QVector<QDateTime> ends;QMap<int,int> lanes;
    for(const auto &task:tasks) {
        if(!dated(schedule,task.id))throw std::invalid_argument("网络图活动缺少有效日期");
        auto span=schedule.dates[task.id];auto visualEnd=std::max(span.start,span.finish).addSecs(qRound64(clearanceDays*86400));
        qsizetype lane=0;while(lane<ends.size() && span.start<ends[lane])++lane;
        if(lane==ends.size())ends.append(visualEnd);else ends[lane]=visualEnd;lanes[task.id]=int(lane);
    }
    return lanes;
}
}
