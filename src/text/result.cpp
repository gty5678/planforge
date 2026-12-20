#include "planforge/text/pfl.h"
#include "planforge/result_codec.h"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <stdexcept>
#include <QFileInfo>
#include <QFile>
#include <QRegularExpression>

namespace pf::text {
QByteArray readBounded(const QString &path,qint64 limit,bool privateFile){
    QFile file(path);
    QFileInfo info(path);
    if(!info.isFile() || (privateFile && info.isSymLink()) || !file.open(QIODevice::ReadOnly))
        throw std::runtime_error("文件缺失或不可读");
    const auto size=file.size();
    if(size<0 || size>limit || size>=INT_MAX)throw std::invalid_argument("文件大小超过限制");
    auto bytes=file.read(size+1);
    if(file.error()!=QFile::NoError || bytes.size()!=size || file.size()!=size)
        throw std::runtime_error("读取失败或文件大小已变化");
    return bytes;
}
QJsonObject readEnvelope(const QByteArray &data){
    // Both container schemas are small objects with large opaque strings.
    // Bound structural tokens before allowing Qt to allocate a JSON tree.
    bool quoted=false,escaped=false;
    int tokens=0;
    for(char ch:data){
        if(escaped){escaped=false;continue;}
        if(quoted && ch=='\\'){escaped=true;continue;}
        if(ch=='"'){quoted=!quoted;continue;}
        if(!quoted && (ch=='{' || ch=='[' || ch==',' || ch==':') && ++tokens>256)
            throw std::invalid_argument("结果或历史容器结构超限");
    }
    auto obj=QJsonDocument::fromJson(data).object();
    if(obj.isEmpty())throw std::invalid_argument("结果或历史 JSON 无效");
    return obj;
}
QByteArray decodeBounded(const QString &encoded,qint64 limit){
    if(encoded.isEmpty() || encoded.size()%4 || encoded.size()/4*3-2>limit)
        throw std::invalid_argument("Base64 长度异常或超限");
    auto raw=encoded.toLatin1();
    auto bytes=QByteArray::fromBase64(raw,QByteArray::AbortOnBase64DecodingErrors);
    if(bytes.size()>limit || bytes.toBase64()!=raw)throw std::invalid_argument("Base64 无效或超限");
    return bytes;
}
QString timestamp(QDateTime t){
    return t.toString(t.time().msec()?"yyyy-MM-dd'T'HH:mm:ss.zzz":t.time().second()?"yyyy-MM-dd'T'HH:mm:ss":"yyyy-MM-dd'T'HH:mm");
}
namespace {
QJsonObject producer(const ScheduleResult &r){
    const auto &s=r.search;
    return {{"build",r.producerBuild},{"pfl_version",1},{"max_candidates",s.maxCandidates},
        {"repair_depth",s.repairDepth},{"horizon_days",s.horizonDays},{"timeout_ms",s.timeoutMs},
        {"max_iterations",s.maxIterations}};
}
QString checksum(const QJsonObject &obj){
    return QString::fromLatin1(QCryptographicHash::hash(QJsonDocument(obj).toJson(QJsonDocument::Compact),
        QCryptographicHash::Sha256).toHex());
}
constexpr auto engine="planforge-0.1.0-pfl1";
}
QByteArray fingerprint(Input input){
    input.catalog={};
    input.comments.clear();
    input.name.clear();
    const auto &o=input.options;
    auto budget=QString("%1/%2/%3/%4/%5").arg(o.maxCandidates).arg(o.repairDepth)
        .arg(o.maxIterations).arg(o.horizonDays).arg(o.timeoutMs);
    if(o.profile==SearchProfile::Portfolio)budget+="/portfolio";
    if(o.profile==SearchProfile::Alns)
        budget+=QString("/alns/%1/%2/%3/%4").arg(o.searchSeed).arg(o.stagnationLimit).arg(o.adaptive).arg(o.excludedOperator);
    return QCryptographicHash::hash(encode(input)+budget.toLatin1(),QCryptographicHash::Sha256);
}
QByteArray resultFile(const ScheduleResult &result,const QString &source){
    if(!result.publishable() || result.stale || result.legacy || result.inputDigest.size()!=32 || source.isEmpty())
        throw std::invalid_argument("排程结果不可发布");
    auto payload=checkedSchedule(result);
    QJsonObject envelope{{"result_schema_version",1},{"engine",engine},{"source",source},
        {"input_sha256",QString::fromLatin1(result.inputDigest.toHex())},
        {"status",result.status==ScheduleStatus::Feasible?"feasible":"partial"},
        {"schedule_v1",QString::fromLatin1(payload.toBase64())}};
    if(!result.producerBuild.isEmpty()){
        envelope["result_schema_version"]=2;
        envelope["engine"]="planforge";
        envelope["producer"]=producer(result);
        envelope["checksum"]=checksum(envelope);
    }
    return QJsonDocument(envelope).toJson();
}
ScheduleResult readResult(const QByteArray &data,const Input &input,const QString &source){
    if(data.size()>resultLimit)throw std::invalid_argument("结果文件超限");
    auto obj=readEnvelope(data);
    const auto digest=fingerprint(input);
    const bool modern=obj["result_schema_version"]==2;
    if(modern){
        auto sum=obj.take("checksum");
        if(sum!=checksum(obj))throw std::invalid_argument("结果摘要不匹配");
    }
    if((!modern && obj["result_schema_version"]!=1) || obj["engine"]!=(modern?"planforge":engine) ||
       source.isEmpty() || obj["source"]!=source || obj["input_sha256"]!=QString::fromLatin1(digest.toHex()))
        throw std::invalid_argument("结果版本、来源或求解输入不匹配");
    auto bytes=decodeBounded(obj["schedule_v1"].toString(),maxScheduleBytes);
    auto result=decodeSchedule(bytes);
    if(modern){
        auto metadata=obj.take("producer").toObject();
        result.producerBuild=metadata["build"].toString();
        static const QRegularExpression build("^[a-f0-9]{64}$");
        if(result.producerBuild.size()!=64 || !build.match(result.producerBuild).hasMatch() || metadata!=producer(result))
            throw std::invalid_argument("求解来源或预算不匹配");
    }
    QMap<int,int> methods,actuals;
    QMap<int,Resource> pool;
    if(!result.methods.isEmpty() && input.model.availableResources)
        for(const auto &r:*input.model.availableResources)pool[r.id]=r;
    for(const auto &a:input.model.tasks){
        if(a.actualMethod)actuals[a.id]=a.actualMethod;
        if(a.methods.isEmpty() || !result.forecast.contains(a.id))continue;
        int method=result.methods.value(a.id);
        if(!a.methods.contains(method) || (a.actualMethod && method!=a.actualMethod) ||
           (a.selection.policy==ModePolicy::Locked && a.selection.method!=method))
            throw std::invalid_argument("归档的施工方式与任务不匹配");
        const auto effective=effectiveActivity(a,method,pool);
        const MethodParameters params{forecastMinutes(effective).value_or(0),effective.trade,
            effective.production.unitsPerCrewHour,effective.production.efficiency};
        if(result.effectiveMethods.value(a.id)!=params || result.remainingMinutes.value(a.id)!=params.minutes)
            throw std::invalid_argument("归档施工方式有效参数不一致");
        methods[a.id]=method;
    }
    if(methods!=result.methods || actuals!=result.actualMethods)throw std::invalid_argument("施工方式记录不一致");
    if(!result.publishable() || result.legacy || result.stale || result.inputDigest!=digest ||
       obj["status"]!=(result.status==ScheduleStatus::Feasible?"feasible":"partial") || obj.size()!=6)
        throw std::invalid_argument("结果信封与载荷不符");
    return result;
}
}
