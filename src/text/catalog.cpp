#include "common.h"
#include <algorithm>

namespace pf::text {
namespace {
struct Group {
    QVector<int> unbound;
    QMap<int,QVector<int>> faces;
};
template<class Table>
void validateLinks(const Table &entities,const QMap<int,Dependency> &links,
                   const CatalogLocations &locations,const QString &section){
    QMap<int,int> degree;
    QMap<int,QSet<int>> next;
    for(const auto &d:links){
        if(!entities.contains(d.predecessor) || !entities.contains(d.successor) ||
           next[d.predecessor].contains(d.successor))
            throw Diagnostic{locations.value({section,d.id}),"PFL300","模板关系重复或端点不存在 "+QString::number(d.id)};
        next[d.predecessor].insert(d.successor);
        degree[d.predecessor]+=0;
        ++degree[d.successor];
    }
    auto ready=degree.keys(0);
    while(!ready.empty()){
        int id=ready.takeLast();
        degree.remove(id);
        for(int child:next.value(id))if(!--degree[child])ready.append(child);
    }
    if(!degree.empty())for(const auto &d:links)if(degree.contains(d.predecessor))
        throw Diagnostic{locations.value({section,d.id}),"PFL500","模板关系循环"};
}
}
void compileCatalog(Input &input,const CatalogLocations &locations){
    auto &m=input.model;
    const auto &c=input.catalog;
    validateLinks(c.processes,c.processLinks,locations,"PROCESS_LINKS");
    validateLinks(c.steps,c.stepLinks,locations,"STEP_LINKS");
    for(const auto &s:c.steps)if(!c.processes.contains(s.templateId))
        throw Diagnostic{locations.value({"WORK_STEPS",s.id}),"PFL300","步骤所属工序不存在"};
    for(const auto &d:c.stepLinks)if(c.steps[d.predecessor].templateId!=c.steps[d.successor].templateId)
        throw Diagnostic{locations.value({"STEP_LINKS",d.id}),"PFL300","步骤关系跨模板"};
    for(const auto &route:c.routes)if(route.alternativeRouteId &&
        (*route.alternativeRouteId==route.id || !c.routes.contains(*route.alternativeRouteId)))
        throw Diagnostic{locations.value({"ROUTES",route.id}),"PFL300","备用路线无效"};
    QSet<int> checked;
    for(const auto &route:c.routes){
        QSet<int> path;
        auto id=route.id;
        while(!checked.contains(id)){
            if(path.contains(id))throw Diagnostic{locations.value({"ROUTES",id}),"PFL500","备用路线循环"};
            path.insert(id);
            const auto next=c.routes[id].alternativeRouteId;
            if(!next)break;
            id=*next;
        }
        checked.unite(path);
    }
    QSet<QPair<int,int>> orders;
    for(const auto &s:c.routeSteps){
        if(!c.routes.contains(s.routeId) || !c.segments.contains(s.segmentId) ||
           (s.reverse && c.segments[s.segmentId].direction==PathDirection::Forward) ||
           orders.contains({s.routeId,s.sortOrder}))
            throw Diagnostic{locations.value({"ROUTE_STEPS",s.id}),"PFL300","路线步骤引用、方向或顺序无效"};
        orders.insert({s.routeId,s.sortOrder});
    }
    if(c.processes.isEmpty() && c.routes.isEmpty()){
        for(const auto &a:std::as_const(m.tasks))if(a.processTemplateId || a.workTemplateStepId || a.templateInstanceId || a.routeTemplateId)
            throw Diagnostic{input.locations[a.id],"PFL300","任务模板引用无效"};
        return;
    }
    QMap<int,QVector<int>> children,faces;
    QMap<int,int> instances;
    QMap<QPair<int,int>,int> members;
    QSet<int> workfaces;
    if(m.availableResources)for(const auto &r:*m.availableResources)
        if(r.type==ResourceType::Workface || r.isWorkface)workfaces.insert(r.id);
    auto tasks=m.tasks;
    std::sort(tasks.begin(),tasks.end(),[](const Activity &a,const Activity &b){
        return std::tie(a.sortOrder,a.id)<std::tie(b.sortOrder,b.id);
    });
    for(const auto &a:tasks){
        if(a.parentId)children[*a.parentId].append(a.id);
        if(a.templateInstanceId==a.id && a.processTemplateId)instances[a.id]=*a.processTemplateId;
        for(const auto &q:a.requirements)if(workfaces.contains(q.resourceId))faces[a.id].append(q.resourceId);
        for(const auto &r:a.resources)if(r.type==ResourceType::Workface || r.isWorkface)faces[a.id].append(r.id);
    }
    QMap<QPair<int,int>,Group> groups;
    QSet<int> scopes;
    for(const auto &a:tasks){
        if((a.routeTemplateId && !c.routes.contains(*a.routeTemplateId)) ||
           (a.processTemplateId && !c.processes.contains(*a.processTemplateId)) ||
           (a.templateInstanceId && instances.value(*a.templateInstanceId)!=a.processTemplateId.value_or(-1)) ||
           (a.workTemplateStepId && (!a.templateInstanceId ||
             c.steps.value(*a.workTemplateStepId).templateId!=a.processTemplateId.value_or(-1))))
            throw Diagnostic{input.locations[a.id],"PFL300","任务模板引用无效"};
        if(a.workTemplateStepId){
            auto key=qMakePair(*a.templateInstanceId,*a.workTemplateStepId);
            if(members.contains(key))throw Diagnostic{input.locations[a.id],"PFL200","实例步骤重复"};
            members[key]=a.id;
        }
        if(!a.processTemplateId)continue;
        int scope=a.parentId.value_or(0);
        scopes.insert(scope);
        auto &group=groups[{scope,*a.processTemplateId}];
        bool spatial=false;
        if(!instances.contains(a.id))for(int id:children.value(a.id,{a.id})){
            const auto bound=faces.value(id);
            spatial|=!bound.isEmpty();
            if(bound.size()==1 && !children.contains(id))group.faces[bound.first()].append(id);
        }
        if(!spatial)group.unbound.append(a.id);
    }
    QSet<QPair<int,int>> pairs;
    for(const auto &d:std::as_const(m.dependencies))pairs.insert({d.predecessor,d.successor});
    auto generate=[&](Dependency d,int from,int to,bool work){
        if(!from || !to || pairs.contains({from,to}))return;
        pairs.insert({from,to});
        d.predecessor=from;
        d.successor=to;
        d.sourceType=work?"work_template":"process_template";
        if(work)d.workTemplateStepRelationId=d.id;
        else d.templateRelationId=d.id;
        d.id=0;
        m.dependencies.append(d);
    };
    for(const auto &d:c.stepLinks)for(int root:instances.keys())
        generate(d,members.value({root,d.predecessor}),members.value({root,d.successor}),true);
    // v1 links are finish-to-start. Only internal edges define an instance boundary.
    QMap<int,int> owner;
    for(const auto &task:tasks)if(task.parentId)owner[task.id]=*task.parentId;
    QSet<int> incoming,outgoing;
    for(const auto &edge:std::as_const(m.dependencies)){
        if(owner.value(edge.predecessor)==owner.value(edge.successor)){
            incoming.insert(edge.successor);
            outgoing.insert(edge.predecessor);
        }
    }
    for(const auto &d:c.processLinks)for(int scope:scopes){
        const auto before=groups.value({scope,d.predecessor});
        const auto after=groups.value({scope,d.successor});
        for(auto [face,left]:before.faces.asKeyValueRange()){
            auto right=after.faces.value(face);
            if(right.empty())continue;
            if(left.size()!=1 || right.size()!=1)
                throw Diagnostic{locations.value({"PROCESS_LINKS",d.id}),"PFL300",
                    QString("工序关系 %1 在作业面 S%2 匹配多个任务，请改用显式依赖").arg(d.id).arg(face)};
            generate(d,left.first(),right.first(),false);
        }
        for(int i=0;i<std::min(before.unbound.size(),after.unbound.size());++i){
            int left=before.unbound[i],right=after.unbound[i];
            auto a=children.value(left),b=children.value(right);
            if(a.empty() && b.empty())generate(d,left,right,false);
            else if((a.empty() || instances.contains(left)) && (b.empty() || instances.contains(right))){
                if(a.empty())a.append(left);
                if(b.empty())b.append(right);
                for(int from:a)if(from==left || !outgoing.contains(from))
                    for(int to:b)if(to==right || !incoming.contains(to))generate(d,from,to,false);
            }
            else if(a.size()==b.size())for(int j=0;j<a.size();++j)generate(d,a[j],b[j],false);
        }
    }
}
}
