#include "common.h"
#include "planforge/text/protocol.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QCryptographicHash>

namespace pf::text {
QJsonObject constraintJson(const QMap<int,QString> &ids,const QMap<int,QString> &resources,
                           int id,const ScheduleConflict &c,const QString &severity){
    using Object=QJsonObject;
    using Value=QJsonValue;
    auto when=[](QDateTime t){return t.isValid()?Value(timestamp(t)):Value();};
    auto interval=[&](Span p){return Object{{"start",when(p.start)},{"finish",when(p.finish)}};};
    auto number=[](auto v){return v?Value(*v):Value();};
    auto taskIds=[&](const QVector<int> &values){
        QJsonArray out;for(int key:values)out.append(ids.value(key));return out;
    };
    return Object{{"task_id",id?Value(ids.value(id)):Value()},{"code",c.code},{"severity",severity},
            {"resource_id",c.resourceId?Value(resources.value(c.resourceId)):Value()},
            {"material_id",c.materialId?Value("M"+QString::number(c.materialId)):Value()},
            {"space_id",c.spaceId?Value(resources.value(c.spaceId)):Value()},
            {"flag",c.flag?Value(flags.value(int(*c.flag))):Value()},{"state",number(c.state)},
            {"blocking_tasks",taskIds(c.blockers)},{"event_id",c.eventId?Value(ids.value(c.eventId)):Value()},
            {"window",interval(c.window)},{"release_at",when(c.releaseAt)},{"ready_at",when(c.readyAt)},
            {"required",number(c.required)},{"available",number(c.available)},{"delay_minutes",Value()},
            {"source",c.source},{"binding",c.binding}};
}
QString sha256(const QByteArray &bytes){
    return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
}
QJsonObject capabilities(){
    return {{"result_envelopes",QJsonArray{1,2}},{"pfl_version",1},{"result_schema_version",1},{"view_schema_version",1},
            {"engine_build",ENGINE_BUILD},{"features",QJsonArray{"solve","present","view","progress-v1","task_execution_modes_v1"}}};
}
Presentation verifyPresentation(const Input &input,const ScheduleResult &result,const QString &snapshotHash,
                                const QByteArray &bytes,const QByteArray &output,const QByteArray &view){
    auto require=[](bool ok){
        if(!ok)throw std::invalid_argument("展示协议版本、摘要、任务或报告不匹配，请检查同包 CLI");
    };
    auto obj=QJsonDocument::fromJson(view).object();
    auto checksum=obj.take("checksum");
    require(checksum==sha256(QJsonDocument(obj).toJson(QJsonDocument::Compact)) &&
            obj["protocol"]==capabilities() && obj["snapshot_sha256"]==snapshotHash &&
            obj["result_sha256"]==sha256(bytes) && obj["report_sha256"]==sha256(output) &&
            obj["input_sha256"]==QString::fromLatin1(result.inputDigest.toHex()));
    Presentation data;
    const auto report=QJsonDocument::fromJson(output).object();
    require(report["status"]==(result.isComplete()?"feasible":"partial") &&
            report["result_schema_version"]==1 && report["input_format_version"]==1 &&
            report["complete"]==result.isComplete() && report["publishable"]==true &&
            report["termination_reason"]==result.termination && report["tasks"].isArray() &&
            report["objectives"].isObject() && report["search"].isObject());
    require(report["project"].toObject()["name"]==input.name &&
            report["candidate_count"]==result.candidates && report["verified_count"]==result.verified);
    for(auto key:{"pending_task_ids","violations","historical_conflicts","diagnostics","timeline","impossible"})
        require(report[key].isArray());
    QMap<QString,int> ids;
    QMap<int,QString> names,taskIds;
    for(const auto &task:input.model.tasks){
        ids.insert(activityId(task),task.id);
        taskIds.insert(task.id,activityId(task));
        names.insert(task.id,task.name);
    }
    auto remaining=names;
    QMap<int,QString> resources;
    for(const auto &a:input.model.tasks)for(const auto &r:a.resources)resources[r.id]=resourceId(r);
    if(input.model.availableResources)for(const auto &r:*input.model.availableResources)resources[r.id]=resourceId(r);
    QJsonArray expanded;
    for(auto row:report["tasks"].toArray()){
        int id=ids.value(row.toObject()["id"].toString());
        auto task=row.toObject();
        if(result.methods.contains(id))require(task["method"]=="XM"+QString::number(result.methods[id]) &&
            task["method_source"]==result.methodSources.value(id));
        else require(!task.contains("method"));
        if(result.actualMethods.contains(id))require(task["actual_method"]=="XM"+QString::number(result.actualMethods[id]));
        require(remaining.contains(id) && task["name"]==remaining.take(id) &&
                task["pending"]==result.pending.contains(id) && task["pending_reason"]==result.pending.value(id) &&
                task["reason"]==result.reasons.value(id) && task["kind"].isString());
        // A desktop-only reference points to the entire ordered list in the
        // authenticated result. Never allocate from a count supplied by JSON.
        if(task.contains("result_constraint_count")){
            const auto causes=result.causes.value(id);
            require(!task.contains("constraints") && task.take("result_constraint_count")==causes.size());
            QJsonArray constraints;
            for(const auto &cause:causes)constraints.append(constraintJson(taskIds,resources,id,cause,"info"));
            task["constraints"]=constraints;
        }
        expanded.append(task);
        for(auto key:{"conflicts","constraints","driving_constraints","productive_intervals","pending_roots","downstream"})
            require(task[key].isArray());
        for(auto key:{"conflicts","constraints","driving_constraints"}){
            for(auto cause:task[key].toArray()){
                auto evidence=cause.toObject();
                require(evidence["task_id"]==task["id"] && evidence["blocking_tasks"].isArray());
                for(auto blocker:evidence["blocking_tasks"].toArray())require(ids.contains(blocker.toString()));
            }
        }
    }
    require(remaining.isEmpty());
    auto known=[&](const auto &map){for(int id:map.keys())require(names.contains(id));};
    known(result.dates);
    known(result.crewAssignments);
    known(result.productiveIntervals);
    known(result.occupancy);
    known(result.forecast);
    known(result.actuals);
    known(result.pending);
    auto pending=result.pendingTaskIds;
    for(auto id:report["pending_task_ids"].toArray())require(pending.remove(ids.value(id.toString())));
    require(pending.isEmpty());
    for(int id:result.pendingTaskIds)require(names.contains(id));
    auto members=report["control_chain"].toObject()["task_ids"];
    require(members.isArray());
    for(auto value:members.toArray()){
        int id=ids.value(value.toString());
        require(id && !data.chain.taskIds.contains(id));
        data.chain.taskIds.insert(id);
    }
    for(bool driving:{false,true}){
        auto links=obj[driving?"driving":"process"];
        require(links.isArray());
        for(auto link:links.toArray()){
            auto parts=link.toArray();
            require(parts.size()==(driving?3:2));
            int a=parts.at(0).toInt(),b=parts.at(1).toInt();
            require(names.contains(a) && names.contains(b));
            if(driving){
                require(!parts.at(2).toString().isEmpty());
                data.chain.drivingLinks.emplace(a,b,parts.at(2).toString());
            }else data.chain.processLinks.emplace(a,b);
        }
    }
    data.report=report;
    data.report["tasks"]=expanded;
    return data;
}
}
