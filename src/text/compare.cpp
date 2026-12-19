#include "common.h"
#include <QJsonArray>
#include <QJsonDocument>

namespace pf::text {
namespace {
using Object=QJsonObject;
using Array=QJsonArray;
using Map=QMap<QString,Object>;
Map index(const Object &report){
    Map result;
    for(auto row:report["tasks"].toArray()){
        auto task=row.toObject();result[task["id"].toString()]=task;
    }
    return result;
}
// Compare the fact ledger separately from the writer's planning projection.
struct Snapshot {
    Map facts;
    QMap<QString,int> assumptions;
    explicit Snapshot(const Input &input,const Map &tasks){
        auto &m=input.model;auto &site=m.site;
        QMap<int,QString> resources;
        if(m.availableResources)for(auto &r:*m.availableResources)resources[r.id]=resourceId(r);
        for(auto &a:m.tasks)for(auto &r:a.resources)resources[r.id]=resourceId(r);
        for(auto &a:m.tasks){
            auto id=activityId(a);
            if(a.eventStatus==EventStatus::Occurred){
                facts["EVENTS/"+id]=tasks[id]["actual"].toObject();
            }
            auto &x=a.execution;
            if(x.status!=ExecutionStatus::Unknown){
                auto actual=tasks[id]["actual"].toObject();
                if(a.actualMethod)actual["actual_method"]="XM"+QString::number(a.actualMethod);
                actual["status"]=executionName(x.status);
                if(x.completedQuantity)actual["unit"]=a.production.unit;
                facts["ACTUALS/"+id]=actual;
            }
        }
        for(auto &material:site.materials){
            facts["MATERIALS/M"+QString::number(material.id)]={{"opening",material.openingStock},
                {"opening_at",timestamp(material.openingAt)},{"unit",material.unit}};
        }
        // Identical ledger rows are additive, including duplicates.
        auto record=[&](QString section,Object fields){
            auto key=section+"/"+QString::fromUtf8(QJsonDocument(fields).toJson(QJsonDocument::Compact));
            fields["count"]=facts.value(key)["count"].toInt()+1;
            facts[key]=fields;
        };
        for(const auto &e:site.stock){
            if(e.kind!=StockKind::Received && e.kind!=StockKind::Consumed)continue;
            record(e.kind==StockKind::Received?"RECEIVED":"ACTUAL_CONSUMPTION",
                {{"material","M"+QString::number(e.materialId)},{"quantity",e.quantity},{"unit",e.unit},
                 {"time",timestamp(e.time)},{"task_id",e.taskId?QJsonValue((e.kind==StockKind::Consumed?"T":"EV")+QString::number(e.taskId)):QJsonValue()}});
        }
        for(const auto &r:site.spaceChanges){
            if(r.taskId)continue;
            record("SPACE_STATE",{{"space_id",resources[r.spaceId]},{"flag",flags[int(r.flag)]},{"value",r.value},{"at",timestamp(r.confirmedAt)}});
        }
        QString section;
        for(auto line:QString::fromUtf8(planningRecords(input)).split('\n',Qt::SkipEmptyParts)){
            if(line.startsWith('['))section=line;
            else if(section!="[FORMAT]")
                ++assumptions[section+" "+line];
        }
    }
};
template<typename T> QStringList keys(const QMap<QString,T> &a,const QMap<QString,T> &b){
    auto result=a.keys()+b.keys();result.removeDuplicates();result.sort();return result;
}
Object side(Object doc){
    doc.remove("tasks");doc.remove("site_timeline");return doc;
}
}
QJsonObject compare(const Input &a,const Input &b){
    auto left=report(a,solve(a));
    auto right=report(b,solve(b));
    auto before=index(left),after=index(right);
    Snapshot x(a,before),y(b,after);
    Array facts,assumptions,changes,added,removed,retained,limits;
    for(auto key:keys(x.facts,y.facts))if(x.facts.value(key)!=y.facts.value(key)){
        facts.append(Object{{"entity",key.section('/',0,0)},{"id",key.section('/',1)},
            {"before",x.facts.contains(key)?QJsonValue(x.facts[key]):QJsonValue()},
            {"after",y.facts.contains(key)?QJsonValue(y.facts[key]):QJsonValue()}});
    }
    for(auto key:keys(x.assumptions,y.assumptions)){
        int delta=y.assumptions.value(key)-x.assumptions.value(key);
        if(delta)assumptions.append(Object{{"record",key},{"count_delta",delta}});
    }
    bool scope=false;
    for(auto key:keys(before,after)){
        if(!before.contains(key)){added.append(key);continue;}
        if(!after.contains(key)){removed.append(key);continue;}
        retained.append(key);
        Object fields;
        for(auto field:{"kind","forecast","method","method_source","effective_trade","effective_minutes","effective_productivity","effective_efficiency","crew_id","occupancy","material_reservations","productive_intervals","pending","pending_reason","driving_constraints"}){
            auto l=before[key].value(field),r=after[key].value(field);
            if(l!=r)fields[field]=Object{{"before",l},{"after",r}};
        }
        scope|=fields.contains("kind");
        if(!fields.isEmpty())changes.append(Object{{"id",key},{"changes",fields}});
    }
    if(!added.isEmpty() || !removed.isEmpty() || scope)limits.append("scope_changed");
    if(!facts.isEmpty())limits.append("facts_changed");
    if(a.options.statusDate!=b.options.statusDate)limits.append("data_date_changed");
    auto &c=a.model.calendar;auto &d=b.model.calendar;
    if(c.exceptions!=d.exceptions || c.sessions!=d.sessions || c.weekendWorking!=d.weekendWorking ||
       c.ignoreNoiseRestrictions!=d.ignoreNoiseRestrictions)limits.append("calendar_changed");
    if(a.model.projectStart!=b.model.projectStart)limits.append("start_changed");
    auto finish=[](const Object &doc){return doc["summary"].toObject()["forecast_finish"].toString();};
    QJsonValue delta;
    if(finish(left).isEmpty() || finish(right).isEmpty())limits.append("missing_complete_finish");
    else if(limits.isEmpty()){
        auto time=[&](const Object &doc){return QDateTime::fromString(finish(doc)+"Z",Qt::ISODateWithMs);};
        delta=time(left).msecsTo(time(right));
    }
    using Baseline=QMap<int,std::tuple<std::optional<Span>,std::optional<int>,int>>;
    auto baseline=[](const Input &input){
        Baseline rows;
        for(const auto &task:input.model.tasks)if(task.previousDates || task.previousCrewId || task.previousMethod)
            rows[task.id]={task.previousDates,task.previousCrewId,task.previousMethod};
        return rows;
    };
    const bool sameBaseline=baseline(a)==baseline(b);
    Object differences,metricLimits;
    const auto l=left["objectives"].toObject(),r=right["objectives"].toObject();
    for(auto key:{"scheduled","pending","pending_penalty","start_deviation_ms","finish_deviation_ms",
                  "crew_changes","switches","crew_idle_ms","late_days"}){
        QString reason;
        if(!limits.isEmpty())reason="comparison_limited";
        else if(!l[key].isDouble() || !r[key].isDouble())reason="not_applicable";
        else if(QString(key)=="switches" && l["location_proxy"]!=r["location_proxy"])reason="location_basis_changed";
        else if(QString(key)=="late_days" && a.options.requiredFinish!=b.options.requiredFinish)reason="deadline_changed";
        else if(!sameBaseline && (QString(key).endsWith("deviation_ms") || QString(key)=="crew_changes"))reason="baseline_changed";
        if(!reason.isEmpty())metricLimits[key]=reason;
        differences[key]=reason.isEmpty()?QJsonValue(r[key].toInteger()-l[key].toInteger()):QJsonValue();
    }
    return {{"objective_limits",metricLimits},{"objective_deltas",differences},{"result_schema_version",1},{"status","compared"},{"baseline",side(left)},{"alternative",side(right)},
        {"added",added},{"removed",removed},{"retained",retained},{"task_changes",changes},{"fact_changes",facts},{"assumption_changes",assumptions},
        {"finish_delta_ms",delta},{"comparison_limits",limits},{"warning",facts.isEmpty()?"":"现场事实不同，不可直接归因于调度优化"}};
}
}
