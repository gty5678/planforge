#include "planforge/text/protocol.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QCryptographicHash>

namespace pf::text {
QString sha256(const QByteArray &bytes){
    return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
}
QJsonObject capabilities(){
    return {{"pfl_version",1},{"result_schema_version",1},{"view_schema_version",1},
            {"engine_build",ENGINE_BUILD},{"features",QJsonArray{"solve","present","view"}}};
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
    QMap<QString,int> ids;
    QMap<int,QString> names;
    for(const auto &task:input.model.tasks){
        ids.insert(activityId(task),task.id);
        names.insert(task.id,task.name);
    }
    auto remaining=names;
    for(auto row:report["tasks"].toArray()){
        int id=ids.value(row.toObject()["id"].toString());
        require(remaining.contains(id) && row.toObject()["name"]==remaining.take(id));
    }
    require(remaining.isEmpty());
    for(int id:result.dates.keys())require(names.contains(id));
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
    return data;
}
}
