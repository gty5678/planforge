#include "planforge/site_conditions.h"
#include <algorithm>
#include <stdexcept>

namespace pf {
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
        const bool initiallyMet=matches;
        while(matches && next!=timeline.cend() && next.key()<span.finish){matches=next->mask==expected;++next;}
        if(matches)continue;
        QString why="状态未知";
        if(initiallyMet)why="作业区间内失效 "+std::prev(next).key().toString(Qt::ISODate);
        else if(next!=timeline.cbegin())why=std::prev(next)->mask==3?"同刻状态冲突":"状态不满足";
        reason=QString("空间 %1：%2 需为%3（%4）").arg(need.spaceId).arg(spaceLabels()[int(need.flag)],need.value?"是":"否",why);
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
    using Key=std::tuple<int,SpaceFlag,QDateTime>;
    QMap<Key,int> confirmed;
    for(const auto &change:model.site.spaceChanges)if(!change.taskId)
        confirmed[{change.spaceId,change.flag,change.confirmedAt}]|=1<<int(change.value);
    for(auto it=confirmed.cbegin();it!=confirmed.cend();++it){
        if(it.value()!=(1|2))continue;
        const auto &[space,flag,time]=it.key();
        ScheduleConflict c{"SPACE_FACT_CONFLICT",0,{}, {time,time}};
        c.spaceId=space;c.flag=flag;c.source="fact";
        result.factIssues[0].append(c);
        result.historicalConflicts[0]<<QString("空间 %1 %2 在 %3 存在同刻矛盾事实")
            .arg(space).arg(spaceLabels()[int(flag)],time.toString(Qt::ISODate));
    }
    for(const auto &change:model.site.spaceChanges){
        auto time=change.taskId?result.dates.value(change.taskId).finish:change.confirmedAt;
        const int fact=confirmed.value({change.spaceId,change.flag,time},0);
        if(change.taskId && fact && (fact&(1<<int(change.value)))==0)
            result.historicalConflicts[change.taskId]<<QString("空间 %1 %2 在 %3 的预测效果与同刻确认冲突，按现场确认处理")
                .arg(change.spaceId).arg(spaceLabels()[int(change.flag)],time.toString(Qt::ISODate));
        else if(change.taskId && fact==(1|2))
            result.historicalConflicts[change.taskId]<<QString("空间 %1 %2 在 %3 的预测效果与同刻矛盾事实并存，按现场事实处理")
                .arg(change.spaceId).arg(spaceLabels()[int(change.flag)],time.toString(Qt::ISODate));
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
