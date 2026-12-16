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
namespace {
QString activityLabel(const QMap<int,QString> &names,int id){
    return names.value(id,"T"+QString::number(id));
}
QString edgeLabel(const Dependency &d,const QMap<int,QString> &names){
    return QString("%1 → %2  间隔=%3 %4  类别=%5")
        .arg(activityLabel(names,d.predecessor),activityLabel(names,d.successor),
             QString::number(d.lagDays,'g',17),d.calendar==LagCalendar::Workday?"工作日":"自然日",d.category);
}
bool sameEffective(const Dependency &a,const Dependency &b){
    return a.lagDays==b.lagDays && a.calendar==b.calendar && a.category==b.category;
}
Record explicitDependency(const Dependency &d,const QMap<int,QString> &names){
    Record r;
    r.at.section="DEPENDENCIES";
    r.at.entity=activityLabel(names,d.predecessor);
    r.fields["@id"].value=r.at.entity;
    r.fields["@arrow"].value="->";
    r.fields["@to"].value=activityLabel(names,d.successor);
    r.fields["lag_days"].value=QString::number(d.lagDays,'g',17);
    r.fields["calendar"].value=token(d.calendar);
    r.fields["category"].value=d.category;
    r.fields["source"].value="manual";
    return r;
}
}
QVector<ProjectDocument::Change> ProjectDocument::detachProcess(int id) const {
    return detachProcess(id,true);
}
QVector<ProjectDocument::Change> ProjectDocument::detachProcess(int id,bool preserveDerived) const {
    return planDetachProcess(id,preserveDerived).changes;
}
ProjectDocument::ProcessDetachPlan ProjectDocument::planDetachProcess(int id,bool preserveDerived) const {
    ProcessDetachPlan plan;
    if(!input_ || !input_->catalog.processes.contains(id))return plan;
    QSet<int> steps;
    for(const auto &step:input_->catalog.steps)if(step.templateId==id)steps.insert(step.id);
    QVector<Change> baseline;
    QSet<int> affectedIds;
    for(const auto &r:syntax_){
        const auto &s=r.at.section;
        if((s=="TASKS" || s=="EVENTS") && field(r,"process").toInt()==id){
            auto detached=r;
            for(auto key:{"process","step","instance"})detached.fields.remove(key);
            baseline.append(Change{r,detached});
            const int taskId=r.at.entity.mid(s=="TASKS"?1:2).toInt();
            affectedIds.insert(taskId);
            plan.removedRecords<<QString("%1 %2 解除工序引用").arg(s,r.at.entity);
        }else if((s=="PROCESSES" && r.at.entity.toInt()==id) ||
                 (s=="WORK_STEPS" && steps.contains(r.at.entity.toInt())) ||
                 (s=="PROCESS_LINKS" && (field(r,"from").toInt()==id || field(r,"to").toInt()==id)) ||
                 (s=="STEP_LINKS" && (steps.contains(field(r,"from").toInt()) || steps.contains(field(r,"to").toInt())))){
            baseline.append(Change{r,{}});
            plan.removedRecords<<QString("删除 %1 %2").arg(s,r.at.entity);
        }
    }
    QMap<int,QString> names;
    for(const auto &a:input_->model.tasks)names[a.id]=activityId(a);
    QMap<QPair<int,int>,Dependency> before,after;
    for(const auto &d:input_->model.dependencies)before[{d.predecessor,d.successor}]=d;
    ProjectDocument baselineDraft=*this;
    auto errors=baselineDraft.applyChanges(revision_,baseline);
    if(!errors.isEmpty()){
        plan.diagnostics=errors;
        return plan;
    }
    const auto afterSnapshot=baselineDraft.snapshot();
    for(const auto &d:afterSnapshot->model.dependencies)after[{d.predecessor,d.successor}]=d;
    QVector<Dependency> disappeared;
    for(auto it=before.cbegin();it!=before.cend();++it){
        const auto &old=it.value();
        const auto found=after.constFind(it.key());
        if(found==after.cend() || !sameEffective(old,found.value())){
            disappeared.append(old);
            plan.disappearedEdges<<edgeLabel(old,names);
            affectedIds.insert(old.predecessor);
            affectedIds.insert(old.successor);
        }
        if(found!=after.cend() && !sameEffective(old,found.value())){
            plan.diagnostics.append({{path_,{},{}},"PFL500",
                QString("删除工序会使关系 %1 的间隔、日历或类别发生变化，无法保持原有施工逻辑")
                    .arg(edgeLabel(old,names))});
        }
    }
    for(auto it=after.cbegin();it!=after.cend();++it){
        if(before.contains(it.key()))continue;
        plan.diagnostics.append({{path_,{},{}},"PFL500",
            QString("删除工序会产生新的有效关系 %1，拒绝静默改变施工逻辑").arg(edgeLabel(it.value(),names))});
    }
    for(int taskId:std::as_const(affectedIds))plan.affectedTasks<<activityLabel(names,taskId);
    if(!plan.diagnostics.isEmpty())return plan;
    if(!preserveDerived){
        plan.changes=baseline;
        return plan;
    }
    QVector<Change> candidate=baseline;
    for(const auto &d:disappeared){
        candidate.append(Change{{},explicitDependency(d,names)});
        plan.solidifiedEdges<<edgeLabel(d,names);
    }
    if(disappeared.isEmpty()){
        plan.changes=baseline;
        return plan;
    }
    ProjectDocument finalDraft=*this;
    auto finalErrors=finalDraft.applyChanges(revision_,candidate);
    if(!finalErrors.isEmpty()){
        plan.diagnostics=finalErrors;
        return plan;
    }
    const auto finalSnapshot=finalDraft.snapshot();
    QMap<QPair<int,int>,Dependency> finalEdges;
    for(const auto &d:finalSnapshot->model.dependencies)finalEdges[{d.predecessor,d.successor}]=d;
    if(finalEdges.size()!=before.size()){
        plan.diagnostics.append({{path_,{},{}},"PFL500","固化声明关系后有效约束数量与原施工逻辑不一致"});
        return plan;
    }
    for(auto it=before.cbegin();it!=before.cend();++it){
        auto found=finalEdges.constFind(it.key());
        if(found==finalEdges.cend() || !sameEffective(it.value(),found.value())){
            plan.diagnostics.append({{path_,{},{}},"PFL500",
                QString("固化声明关系后 %1 的约束与原施工逻辑不一致").arg(edgeLabel(it.value(),names))});
            return plan;
        }
    }
    plan.changes=candidate;
    return plan;
}
QVector<ProjectDocument::Change> ProjectDocument::copyProcesses(const ProjectDocument &source,const QSet<int> &selection) const {
    if(!input_ || !source.input_)return {};
    const QStringList sections{"PROCESSES","WORK_STEPS","PROCESS_LINKS","STEP_LINKS"};
    QMap<QString,QSet<int>> occupied;
    QMap<QString,QMap<int,int>> ids;
    QMap<QString,int> cursor;
    for(const auto &r:syntax_)if(sections.contains(r.at.section))
        occupied[r.at.section].insert(r.at.entity.toInt());
    auto include=[&](const Record &r){
        const auto &section=r.at.section;
        if(!sections.contains(section))return false;
        if(selection.isEmpty())return true;
        if(section=="PROCESSES")return selection.contains(r.at.entity.toInt());
        if(section=="WORK_STEPS")return selection.contains(field(r,"process").toInt());
        auto owner=[&](QString key){
            auto id=field(r,key).toInt();
            return section=="PROCESS_LINKS"?id:source.input_->catalog.steps.value(id).templateId;
        };
        return selection.contains(owner("from")) && selection.contains(owner("to"));
    };
    for(const auto &r:source.syntax_)if(include(r)){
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
        if(!include(r))continue;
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
