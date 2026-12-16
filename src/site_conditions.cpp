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
