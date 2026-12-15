#include "planforge/text/project_document.h"

namespace pf::text {
namespace {
QString field(const Record &r,const QString &key){return r.fields.value(key).value;}
}
QVector<ProjectDocument::Change> ProjectDocument::detachRoute(int id) const {
    QVector<Change> changes;
    if(!input_ || !input_->catalog.routes.contains(id))return changes;
    for(const auto &r:syntax_){
        const auto &s=r.at.section;
        if((s=="ROUTES" && r.at.entity.toInt()==id) ||
           (s=="ROUTE_STEPS" && field(r,"route").toInt()==id))
            changes.append(Change{r,{}});
        else if((s=="TASKS" || s=="EVENTS") && field(r,"route").toInt()==id){
            auto detached=r;
            detached.fields.remove("route");
            changes.append(Change{r,detached});
        }else if(s=="ROUTES" && field(r,"alternative").toInt()==id){
            auto updated=r;
            updated.fields.remove("alternative");
            changes.append(Change{r,updated});
        }
    }
    return changes;
}
QVector<ProjectDocument::Change> ProjectDocument::detachProcess(int id) const {
    QVector<Change> changes;
    if(!input_ || !input_->catalog.processes.contains(id))return changes;
    QSet<int> steps;
    for(const auto &step:input_->catalog.steps)if(step.templateId==id)steps.insert(step.id);
    for(const auto &r:syntax_){
        const auto &s=r.at.section;
        if((s=="TASKS" || s=="EVENTS") && field(r,"process").toInt()==id){
            auto detached=r;
            for(auto key:{"process","step","instance"})detached.fields.remove(key);
            changes.append(Change{r,detached});
        }else if((s=="PROCESSES" && r.at.entity.toInt()==id) ||
                 (s=="WORK_STEPS" && steps.contains(r.at.entity.toInt())) ||
                 (s=="PROCESS_LINKS" && (field(r,"from").toInt()==id || field(r,"to").toInt()==id)) ||
                 (s=="STEP_LINKS" && (steps.contains(field(r,"from").toInt()) || steps.contains(field(r,"to").toInt()))))
            changes.append(Change{r,{}});
    }
    return changes;
}

QVector<ProjectDocument::Change> ProjectDocument::copyProcesses(const ProjectDocument &source) const {
    if(!input_ || !source.input_)return {};
    const QStringList sections{"PROCESSES","WORK_STEPS","PROCESS_LINKS","STEP_LINKS"};
    QMap<QString,QSet<int>> occupied;
    QMap<QString,QMap<int,int>> ids;
    QMap<QString,int> cursor;
    for(const auto &r:syntax_)if(sections.contains(r.at.section))
        occupied[r.at.section].insert(r.at.entity.toInt());
    for(const auto &r:source.syntax_)if(sections.contains(r.at.section)){
        auto &next=cursor[r.at.section];
        do{
            if(next==INT_MAX)throw std::overflow_error("模板编号空间已满");
            ++next;
        }while(occupied.value(r.at.section).contains(next));
        ids[r.at.section][r.at.entity.toInt()]=next;
    }
    QVector<Change> changes;
    QSet<QString> trades;
    for(auto r:source.syntax_){
        const auto &section=r.at.section;
        if(!sections.contains(section))continue;
        auto map=[&](QString key,QString target){
            auto old=field(r,key).toInt();
            r.fields[key].value=QString::number(ids.value(target).value(old));
        };
        map("@id",section);
        if(section=="WORK_STEPS")map("process","PROCESSES");
        if(section=="PROCESS_LINKS" || section=="STEP_LINKS"){
            auto target=section=="PROCESS_LINKS"?"PROCESSES":"WORK_STEPS";
            map("from",target);
            map("to",target);
        }else trades.insert(r.fields.contains("trade")?field(r,"trade"):QString("杂工"));
        r.at.entity=field(r,"@id");
        changes.append(Change{{},r});
    }
    for(const auto &r:source.syntax_)if(r.at.section=="TRADES" && trades.contains(field(r,"name")) &&
            !input_->catalog.trades.contains(field(r,"name")))changes.append(Change{{},r});
    return changes;
}

QVector<Diagnostic> ProjectDocument::sequenceFaces(quint64 expected,int parent,const QVector<int> &ordered,
                                                   int lag,LagCalendar calendar){
    if(!input_ || ordered.size()<2 || lag<0)return {{{},"PFL500","请选择至少两个作业面与非负间隔"}};
    QSet<int> valid,faces,parents;
    for(const auto &a:input_->model.tasks)if(a.parentId)parents.insert(*a.parentId);
    for(const auto &a:input_->model.tasks)if(a.parentId==parent && !parents.contains(a.id))valid.insert(a.id);
    QSet<int> workfaces;
    if(input_->model.availableResources)for(const auto &r:*input_->model.availableResources)
        if(r.enabled && r.servesAsWorkface())workfaces.insert(r.id);
    QMap<int,QVector<int>> bindings;
    for(const auto &a:input_->model.tasks)if(valid.contains(a.id))
        for(const auto &q:a.requirements)if(workfaces.contains(q.resourceId))bindings[a.id]<<q.resourceId;
    QMap<QPair<int,int>,Dependency> links;
    for(const auto &d:input_->model.dependencies)links[{d.predecessor,d.successor}]=d;
    QVector<Change> changes;
    int previous=0;
    for(int task:ordered){
        const auto bound=bindings.value(task);
        if(bound.size()!=1 || faces.contains(bound.first()))return {{{},"PFL500","子任务必须各自对应不同的一个作业面"}};
        faces.insert(bound.first());
        if(previous){
            auto existing=links.constFind({previous,task});
            if(existing!=links.cend()){
                if(existing->lagDays!=lag || existing->calendar!=calendar)
                    return {{{},"PFL500","已存在的关系日历或间隔与本次设置冲突"}};
            }else{
                Record r;
                r.at.section="DEPENDENCIES";
                r.fields["@id"].value="T"+QString::number(previous);
                r.fields["@arrow"].value="->";
                r.fields["@to"].value="T"+QString::number(task);
                r.fields["lag_days"].value=QString::number(lag);
                r.fields["calendar"].value=token(calendar);
                changes.append(Change{{},r});
            }
        }
        previous=task;
    }
    return applyChanges(expected,changes);
}
}
