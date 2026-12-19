#include "planforge/text/project_document.h"
#include "common.h"

namespace pf::text {
TaskMatch matchTask(const Activity *before,const Activity *after){
    if(!before)return {TaskMatch::Added,"新增"};
    if(!after)return {TaskMatch::Removed,"已删除"};
    const auto &a=*before,&b=*after;
    if(a.id!=b.id)return {TaskMatch::Uncertain,"编号不同"};
    if(a.name!=b.name)return {TaskMatch::Uncertain,"名称不同"};
    if(a.type!=b.type)return {TaskMatch::Uncertain,"类型不同"};
    if(a.parentId!=b.parentId)return {TaskMatch::Uncertain,"父级不同"};
    if(a.trade!=b.trade)return {TaskMatch::Uncertain,"工种不同"};
    if(a.processTemplateId!=b.processTemplateId || a.workTemplateStepId!=b.workTemplateStepId ||
       a.templateInstanceId!=b.templateInstanceId || a.routeTemplateId!=b.routeTemplateId)
        return {TaskMatch::Uncertain,"模板、步骤、实例或路线不同"};
    if(a.durationMinutes!=b.durationMinutes)return {TaskMatch::Changed,"工期变化"};
    if(a.calendar!=b.calendar || a.priority!=b.priority || a.earliestStart!=b.earliestStart ||
       a.crewRequired!=b.crewRequired || a.noisy!=b.noisy)return {TaskMatch::Changed,"排程属性变化"};
    return {TaskMatch::Same,"匹配字段一致"};
}

QVector<Diagnostic> ProjectDocument::approve(const ScheduleResult &result){
    if(!input_ || result.status!=ScheduleStatus::Feasible || result.stale || result.legacy || result.inputDigest!=fingerprint(*input_))
        return fileError(path_,"没有可批准的当前结果");
    if(result.dates.isEmpty())return fileError(path_,"没有可批准的日期");
    auto baseline=*input_;
    for(auto &a:baseline.model.tasks){
        a.previousMethod=result.methods.value(a.id);
        a.previousDates.reset();
        a.previousCrewId.reset();
        a.previousProductiveIntervals.reset();
        if(result.dates.contains(a.id))a.previousDates=result.dates[a.id];
        if(result.crewAssignments.contains(a.id))a.previousCrewId=result.crewAssignments[a.id];
        if(result.productiveIntervals.contains(a.id))a.previousProductiveIntervals=result.productiveIntervals[a.id];
    }
    return writeBaseline(baseline);
}

QVector<Diagnostic> ProjectDocument::importBaseline(const QString &source,const Input &previous,
                                                   const ScheduleResult &result,QStringList &preview){
    preview.clear();
    if(!input_ || source!=path_ || !result.publishable() || result.stale || result.legacy ||
       result.inputDigest!=fingerprint(previous))return fileError(path_,"历史来源或结果无效");
    if(result.inputDigest==fingerprint(*input_)){
        if(result.status==ScheduleStatus::Partial)return fileError(path_,"部分排程不能替换完整基线");
        preview<<QString("输入一致，替换基准，共 %1 项日期。").arg(result.dates.size());
        return approve(result);
    }
    QMap<int,Activity> old;
    QSet<int> parents;
    for(const auto &a:previous.model.tasks){
        old[a.id]=a;
        if(a.parentId)parents.insert(*a.parentId);
    }
    auto baseline=*input_;
    for(const auto &a:baseline.model.tasks)if(a.parentId)parents.insert(*a.parentId);
    auto crews=[](const Input &input){
        QMap<int,QString> names;
        if(input.model.availableResources)for(const auto &r:*input.model.availableResources)
            if(r.type==ResourceType::Crew && r.enabled)names.insert(r.id,r.name);
        return names;
    };
    auto before=crews(previous),now=crews(baseline);
    int count=0;
    for(auto &a:baseline.model.tasks){
        auto prior=old.constFind(a.id);
        auto match=matchTask(prior==old.cend()?nullptr:&prior.value(),&a);
        old.remove(a.id);
        auto span=result.dates.value(a.id);
        auto id=activityId(a)+" "+a.name;
        auto crew=result.crewAssignments.value(a.id);
        QString conflict;
        if(!match.compatible())conflict=match.reason;
        else if(parents.contains(a.id))conflict="汇总任务";
        else if(!span.start.isValid() || !span.finish.isValid() || span.start>span.finish)conflict="缺少有效日期";
        else if(crew && (!now.contains(crew) || !before.contains(crew) || now[crew]!=before[crew]))conflict="班组失效或名称变化";
        auto end=span.start;
        for(const auto &part:result.productiveIntervals.value(a.id)){
            if(!part.start.isValid() || !part.finish.isValid() || part.start<end ||
               part.start>=part.finish || part.finish>span.finish){if(conflict.isEmpty())conflict="工作区间无效";}
            end=part.finish;
        }
        if(!conflict.isEmpty()){preview<<"跳过（"+conflict+"） "+id;continue;}
        ++count;
        a.previousMethod=a.methods.contains(result.methods.value(a.id))?result.methods.value(a.id):0;
        a.previousDates=span;
        a.previousCrewId.reset();
        a.previousProductiveIntervals.reset();
        if(crew)a.previousCrewId=crew;
        if(result.productiveIntervals.contains(a.id))a.previousProductiveIntervals=result.productiveIntervals.value(a.id);
        preview<<"导入（"+match.reason+"） "+id+"  "+timestamp(span.start)+" → "+timestamp(span.finish)+
            (crew?"  C"+QString::number(crew):QString())+QString("  %1 段").arg(result.productiveIntervals.value(a.id).size());
    }
    for(const auto &a:old)preview<<"跳过（已删除） "+activityId(a)+" "+a.name;
    if(!count)return fileError(path_,"没有可可靠映射的历史活动");
    preview.prepend(QString("输入已变化，导入 %1 项，跳过项保留原基准。PFL v1 无永久标识，同编号同属性的重建任务无法区分，请核对明细。").arg(count));
    return writeBaseline(baseline);
}

}
