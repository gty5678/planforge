#include "pfl_compare_dialog.h"
#include "pfl_tools.h"
#include "planforge/text/protocol.h"
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QThread>
#include <stdexcept>

namespace pf::ui {
namespace {
const QMap<QString,QString> names{
    {"driving_constraints","绑定证据"},{"kind","活动类型"},{"forecast","预测区间"},{"crew_id","班组"},{"occupancy","占用"},
    {"material_reservations","材料预留"},{"productive_intervals","工作区间"},{"pending","待排"},
    {"pending_reason","待排原因"},{"start","开始"},{"finish","结束"},{"remaining_minutes","剩余分钟"},
    {"status","状态"},{"quantity","数量"},{"material","材料"},{"time","时刻"},{"unit","单位"},
    {"opening","期初数量"},{"opening_at","盘点时刻"},{"count","笔数"},{"ACTUALS","实绩"},
    {"MATERIALS","库存"},{"EVENTS","事件"},{"SPACE_STATE","空间状态"},{"RECEIVED","实收"},
    {"ACTUAL_CONSUMPTION","实耗"},{"resource_id","资源"},{"resource","资源"},{"task_id","任务"},
    {"demand","需求"},{"completed_quantity","已完成量"},{"work_intervals","实际工作区间"}
};
void check(bool ok){
    if(!ok)throw std::runtime_error("比较结果格式、字段类型或版本不兼容");
}
QString describe(QJsonValue value,int depth=0){
    check(depth<16);
    if(value.isNull())return "—";
    if(value.isBool())return value.toBool()?"是":"否";
    QStringList parts;
    if(value.isObject()){
        const auto obj=value.toObject();
        for(auto k:obj.keys())parts<<names.value(k,k)+" "+describe(obj[k],depth+1);
    }else if(value.isArray()){
        for(auto item:value.toArray())parts<<describe(item,depth+1);
    }else return value.toVariant().toString();
    return parts.isEmpty()?"无":parts.join(" · ");
}
void readChanges(ComparisonReport &result){
    const auto &data=result.data;
    for(auto field:{"added","removed","task_changes","fact_changes","assumption_changes","comparison_limits"})
        check(data[field].isArray());
    for(auto v:data["comparison_limits"].toArray())check(v.isString());
    if(!data["comparison_limits"].toArray().isEmpty())check(data["finish_delta_ms"].isNull());
    if(data.contains("retained")){
        check(data["retained"].isArray());
        for(auto id:data["retained"].toArray())check(id.isString());
    }
    for(QString key:{"added","removed"})for(auto id:data[key].toArray()){
        check(id.isString());
        result.tasks.append({id.toString(),key=="added"?"新增":"删除","—","—"});
    }
    for(QJsonValue row:data["task_changes"].toArray()){
        if(QThread::currentThread()->isInterruptionRequested())return;
        const auto changes=row["changes"].toObject();
        check(row["id"].isString() && !changes.empty());
        for(auto k:changes.keys()){
            auto pair=changes[k];
            check(pair.isObject());
            for(auto side:{"before","after"}){
                auto v=pair[side];
                check(!v.isUndefined());
                if(k=="pending")check(v.isBool());
                if(k=="kind" || k=="pending_reason")check(v.isString());
                if(k=="crew_id")check(v.isString() || v.isNull());
                if(k=="forecast")check(v.isNull() || (v["start"].isString() && v["finish"].isString()));
                if(k=="productive_intervals" || k=="occupancy" || k=="material_reservations")check(v.isArray());
            }
            result.tasks.append({row["id"].toString(),names.value(k,k),describe(pair["before"]),describe(pair["after"])});
        }
    }
    for(QJsonValue row:data["fact_changes"].toArray()){
        check(row["entity"].isString() && row["id"].isString());
        for(auto key:{"before","after"})check(row[key].isObject() || row[key].isNull());
        auto entity=row["entity"].toString(),id=row["id"].toString();
        result.facts.append({names.value(entity,entity),id.startsWith('{')?"台账":id,describe(row["before"]),describe(row["after"])});
    }
    for(QJsonValue row:data["assumption_changes"].toArray()){
        check(row["record"].isString() && row["count_delta"].isDouble());
        auto record=row["record"].toString();
        result.assumptions.append({record.section(' ',0,0),describe(row["count_delta"]),record.section(' ',1)});
    }
}
void validate(ComparisonReport &result){
    result.data=QJsonDocument::fromJson(result.raw).object();
    const auto &data=result.data;
    check(data["status"]=="compared" && data["result_schema_version"]==1 && data["warning"].isString());
    check(data["objective_limits"].isObject() && data["objective_deltas"].isObject());
    auto numeric=[](QJsonValue v){return v.isNull() || v.isUndefined() || v.isDouble();};
    check(numeric(data["finish_delta_ms"]));
    for(auto v:data["objective_deltas"].toObject())check(numeric(v));
    for(auto v:data["objective_limits"].toObject())check(v.isString());
    for(auto name:{"baseline","alternative"}){
        auto side=data[name],obj=side["objectives"],search=side["search"];
        check(side["result_schema_version"]==1 && side["input_format_version"]==1);
        check(QStringList{"feasible","partial","infeasible","invalid","diagnostic"}.contains(side["status"].toString()));
        check(obj["scheduled"].isDouble() && obj["pending"].isDouble());
        for(auto key:{"pending_penalty","start_deviation_ms","finish_deviation_ms","crew_changes","switches","crew_idle_ms","late_days"})
            check(numeric(obj[key]));
        auto finish=obj["forecast_finish"];
        check(finish.isNull() || finish.isUndefined() || finish.isString());
        check(search["requested"].isString() && (search["strategy"].isString() || search["strategy"].isNull()));
        for(auto key:{"max_candidates","timeout_ms","max_iterations","horizon_days","repair_depth"})check(search[key].isDouble());
    }
    readChanges(result);
}
}
ComparisonReport compareSnapshots(const QByteArray &base,const QString &file,CliOptions options){
    auto cancelled=[] {return QThread::currentThread()->isInterruptionRequested();};
    auto alt=text::readBounded(file,text::maxBytes);
    QTemporaryDir dir;
    auto a=writeSnapshot(dir,"baseline.pfl",base),b=writeSnapshot(dir,"alternative.pfl",alt);
    if(cancelled())return {};
    QEventLoop loop;
    QTimer poll;
    CliReply reply;
    CliProcess cli(options);
    bool finished=false;
    cli.completed=[&](CliReply r){reply=std::move(r);finished=true;loop.quit();};
    QObject::connect(&poll,&QTimer::timeout,&loop,[&]{if(cancelled())cli.cancel();});
    poll.start(25);
    cli.start({"compare",a,b,"--json","--identity"});
    if(!finished)loop.exec();
    if(cancelled() || reply.cancelled)return {};
    if(!reply.error.isEmpty() || reply.code!=0){
        auto problem=reply.error.isEmpty()?QString("CLI 退出码 %1 · ").arg(reply.code)+QString::fromUtf8(reply.output.left(2048)):reply.error;
        throw std::runtime_error((problem+" "+QString::fromUtf8(reply.diagnostic)).toStdString());
    }
    ComparisonReport result;
    result.raw=std::move(reply.output);
    validate(result);
    if(cancelled())return {};
    result.baseHash=text::sha256(base);result.otherHash=text::sha256(alt);
    check(result.data["engine_build"]==text::capabilities()["engine_build"] &&
          result.data["baseline_sha256"]==result.baseHash && result.data["alternative_sha256"]==result.otherHash);
    result.diff=sourceDiff(base,alt);
    auto index=[&](const QByteArray &bytes,QString side){
        text::Document records;
        if(!text::scanRecords(bytes,side,records).empty())return;
        const auto lines=QString::fromUtf8(bytes).split('\n');
        for(const auto &record:records){
            if(record.at.section!="TASKS" && record.at.section!="EVENTS")continue;
            result.inputLines[record.at.entity]<<QString("%1 L%2  %3").arg(side).arg(record.at.line).arg(lines.value(record.at.line-1));
        }
    };
    index(base,"当前");
    index(alt,"外部");
    if(base!=text::readBounded(a,text::maxBytes,true) || alt!=text::readBounded(b,text::maxBytes,true) ||
       alt!=text::readBounded(file,text::maxBytes))throw std::runtime_error("输入已改变，请重新比较");
    return result;
}
}
