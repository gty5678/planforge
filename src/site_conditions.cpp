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
namespace {
struct State {bool actual=false;int mask=0;};
using Timeline=QMap<QDateTime,State>;
Timeline changes(const SiteConditions &site,const SpaceRule &need,const ScheduleResult &result,const WorkCalendar *control){
    Timeline timeline;
    for(const auto &change:site.spaceChanges){
        if(control)control->poll();
        if(change.spaceId!=need.spaceId || change.flag!=need.flag)continue;
        auto time=change.taskId?result.dates.value(change.taskId).finish:change.confirmedAt;
        if(!time.isValid())continue;
        auto &state=timeline[time];
        if(!change.taskId && !state.actual)state={true,0};
        if(!state.actual || !change.taskId)state.mask|=1<<int(change.value);
    }
    return timeline;
}
}
QDateTime spaceOpening(const SiteConditions &site,int taskId,const Span &span,const ScheduleResult &result,QString &reason,const WorkCalendar *control,QVector<ScheduleConflict> *trace){
    for(const auto &need:site.spaceRequirements){
        if(control)control->poll();
        if(need.taskId!=taskId)continue;
        const auto timeline=changes(site,need,result,control);const int expected=1<<int(need.value);
        auto next=timeline.upperBound(span.start);
        bool matches=next!=timeline.cbegin() && std::prev(next)->mask==expected;
        while(matches && next!=timeline.cend() && next.key()<span.finish){matches=next->mask==expected;++next;}
        if(matches)continue;
        reason=QString("空间 %1：%2 需为%3（状态未知、冲突或未满足）").arg(need.spaceId).arg(spaceLabels()[int(need.flag)],need.value?"是":"否");
        while(next!=timeline.cend() && next->mask!=expected)++next;
        const auto opening=next==timeline.cend()?QDateTime():next.key();
        if(trace){
            ScheduleConflict c{opening.isValid()?"SPACE_READY":"SPACE_WINDOW",need.spaceId,{},span};
            c.spaceId=need.spaceId;c.flag=need.flag;c.state=need.value;
            c.readyAt=c.releaseAt=opening;
            c.source=opening.isValid()?(next->actual?"fact":"forecast"):"unknown";
            for(const auto &change:site.spaceChanges){
                if(!change.taskId || change.spaceId!=need.spaceId || change.flag!=need.flag)continue;
                auto time=result.dates.value(change.taskId).finish;
                if(opening.isValid() ? (!next->actual && time==opening && change.value==need.value)
                                    : (change.value!=need.value || !time.isValid()))
                    c.blockers.append(change.taskId);
            }
            trace->append(c);
        }
        return opening;
    }
    return span.start;
}
void auditSite(const ScheduleModel &model,ScheduleResult &result){
    result.siteTimeline.clear();
    const auto site=compiledSite(model);
    for(const auto &change:model.site.spaceChanges){
        auto time=change.taskId?result.dates.value(change.taskId).finish:change.confirmedAt;
        result.siteTimeline<<QString("%1  空间 %2  %3=%4  %5").arg(time.isValid()?time.toString(Qt::ISODate):"待定").arg(change.spaceId)
            .arg(spaceLabels()[int(change.flag)],change.value?"是":"否",change.taskId?QString("预测 · 任务 %1 完成").arg(change.taskId):"事实");
    }
    for(auto it=result.forecast.cbegin();it!=result.forecast.cend();++it){
        QString reason;
        QVector<ScheduleConflict> trace;
        if(spaceOpening(site,it.key(),result.dates.value(it.key()),result,reason,&model.calendar,&trace)!=it->start){
            result.violations[it.key()]<<reason;
            if(!trace.isEmpty()){
                trace.last().code="SPACE_VIOLATION";
                result.hardIssues[it.key()].append(trace.last());
            }
        }
    }
    result.siteTimeline.sort();
}
}
