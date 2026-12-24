#include <cmath>
#include "planforge/site_conditions.h"
#include <algorithm>
#include <stdexcept>

namespace pf {
QStringList spaceLabels(){return {"已移交","可进入","施工限制","养护保护","封闭","已验收"};}
SiteConditions compiledSite(const ScheduleModel &model){
    auto site=model.site;if(site.spaceChanges.isEmpty())return site;
    QSet<QPair<int,SpaceFlag>> tracked;
    for(const auto &change:site.spaceChanges)if(change.flag==SpaceFlag::Closed || change.flag==SpaceFlag::Protected)
        tracked.insert({change.spaceId,change.flag});
    for(const auto &task:model.tasks)for(const auto &resource:task.resources){
        for(auto flag:{SpaceFlag::Closed,SpaceFlag::Protected}){
            if(!tracked.contains({resource.id,flag}))continue;
            const auto same=[&](const SpaceRule &rule){return rule.spaceId==resource.id && rule.flag==flag && rule.taskId==task.id;};
            if(std::any_of(site.spaceRequirements.cbegin(),site.spaceRequirements.cend(),same))continue;
            if(std::any_of(site.spaceChanges.cbegin(),site.spaceChanges.cend(),[&](const SpaceRule &rule){return same(rule) && !rule.value;}))continue;
            site.spaceRequirements.append({resource.id,flag,false,task.id,{}});
        }
    }
    return site;
}
void validateSite(const ScheduleModel &model,const ScheduleOptions &options){
    validateStock(model,options);
    QSet<int> spaces,leaves,parents;
    auto collect=[&](const Resource &resource){if(resource.type==ResourceType::Workface || resource.type==ResourceType::Access)spaces.insert(resource.id);};
    if(model.availableResources)for(const auto &resource:*model.availableResources)collect(resource);
    for(const auto &task:model.tasks){
        leaves.insert(task.id);if(task.parentId)parents.insert(*task.parentId);
        for(const auto &resource:task.resources)collect(resource);
    }
    leaves.subtract(parents);
    const auto boundary=civil(options.statusDate,model.calendar.sessions.first().first);
    auto check=[&](const SpaceRule &rule){
        if(!spaces.contains(rule.spaceId) || rule.flag<SpaceFlag::HandedOver || rule.flag>SpaceFlag::Accepted || (rule.taskId && !leaves.contains(rule.taskId)))
            throw std::invalid_argument("空间状态引用了无效空间、属性或末级任务");
    };
    for(const auto &change:model.site.spaceChanges){
        check(change);
        if(bool(change.taskId)==change.confirmedAt.isValid() || (boundary.isValid() && change.confirmedAt>boundary))throw std::invalid_argument("空间变化只能选择基准时刻前的事实或工序完成触发");
    }
    for(const auto &need:model.site.spaceRequirements){
        check(need);if(!need.taskId || need.confirmedAt.isValid())throw std::invalid_argument("空间前置条件缺少任务");
    }
}
void validateStock(const ScheduleModel &model,const ScheduleOptions &options){
    const auto boundary=civil(options.statusDate,model.calendar.sessions.first().first);
    QMap<int,QString> units;QSet<int> events,tasks,parents;
    for(const auto &task:model.tasks){
        if(task.parentId)parents.insert(*task.parentId);
        if(task.type==ActivityType::Milestone)events.insert(task.id);else tasks.insert(task.id);
    }
    tasks.subtract(parents);
    for(const auto &material:model.site.materials){
        if(material.id<=0 || units.contains(material.id) || material.name.trimmed().isEmpty() || material.unit.trimmed().isEmpty() ||
            !std::isfinite(material.openingStock) || !material.openingAt.isValid() || (boundary.isValid() && material.openingAt>boundary))
            throw std::invalid_argument("材料编号、名称、单位、期初数量或基准时间无效");
        units.insert(material.id,material.unit);
    }
    QMap<int,double> totals;
    for(const auto &material:model.site.materials)totals[material.id]=std::fabs(material.openingStock);
    for(const auto &entry:model.site.stock){
        if(!units.contains(entry.materialId) || units[entry.materialId]!=entry.unit || !std::isfinite(entry.quantity) || entry.quantity<=0 ||
           entry.kind<StockKind::Pending || entry.kind>StockKind::Demand)throw std::invalid_argument("材料不存在、单位不一致、类型或数量无效");
        const bool usage=entry.kind==StockKind::Demand || entry.kind==StockKind::Consumed;
        if(usage?!tasks.contains(entry.taskId):(entry.taskId && !events.contains(entry.taskId)))throw std::invalid_argument("消耗须关联活动，到货来源须为事件");
        const bool fact=entry.kind==StockKind::Consumed || entry.kind==StockKind::Received;
        if(fact && (!entry.time.isValid() || (boundary.isValid() && entry.time>boundary)))throw std::invalid_argument("实际出入库时间缺失或晚于基准时刻");
        if(entry.kind==StockKind::Expected && entry.time.isValid()==bool(entry.taskId))throw std::invalid_argument("预计到货请指定时间或来源事件，二选一");
        if((entry.kind==StockKind::Pending || entry.kind==StockKind::Demand) && entry.time.isValid())throw std::invalid_argument("待到货或开始需求不能填写时间");
        if(entry.kind!=StockKind::Pending){
            double &total=totals[entry.materialId];
            if(!std::isfinite(total) || !std::isfinite(total+entry.quantity))
                throw std::invalid_argument("材料库存累计数量超出可表示范围：M"+std::to_string(entry.materialId));
            total+=entry.quantity;
        }
    }
    for(const auto &material:model.site.materials)
        if(!std::isfinite(totals.value(material.id)))throw std::invalid_argument(("材料库存累计数量超出可表示范围："+material.name).toStdString());
}
}
