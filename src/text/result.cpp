#include "planforge/text/pfl.h"
#include "planforge/result_codec.h"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <stdexcept>
#include <QRegularExpression>

namespace pf::text {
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
    input.sourceDb.clear();
    input.sourceRun=0;
    input.name.clear();
    const auto &o=input.options;
    auto budget=QString("%1/%2/%3/%4/%5").arg(o.maxCandidates).arg(o.repairDepth)
        .arg(o.maxIterations).arg(o.horizonDays).arg(o.timeoutMs);
    return QCryptographicHash::hash(encode(input)+budget.toLatin1(),QCryptographicHash::Sha256);
}
QByteArray resultFile(const ScheduleResult &result,const QString &source){
    if(!result.publishable() || result.stale || result.legacy || result.inputDigest.size()!=32 || source.isEmpty())
        throw std::invalid_argument("排程结果不可发布");
    QJsonObject envelope{{"result_schema_version",1},{"engine",engine},{"source",source},
        {"input_sha256",QString::fromLatin1(result.inputDigest.toHex())},
        {"status",result.status==ScheduleStatus::Feasible?"feasible":"partial"},
        {"schedule_v1",QString::fromLatin1(encodeSchedule(result).toBase64())}};
    if(!result.producerBuild.isEmpty()){
        envelope["result_schema_version"]=2;
        envelope["engine"]="planforge";
        envelope["producer"]=producer(result);
        envelope["checksum"]=checksum(envelope);
    }
    return QJsonDocument(envelope).toJson();
}
ScheduleResult readResult(const QByteArray &data,const Input &input,const QString &source){
    auto obj=QJsonDocument::fromJson(data).object();
    const auto digest=fingerprint(input);
    const bool modern=obj["result_schema_version"]==2;
    if(modern){
        auto sum=obj.take("checksum");
        if(sum!=checksum(obj))throw std::invalid_argument("结果摘要不匹配");
    }
    if((!modern && obj["result_schema_version"]!=1) || obj["engine"]!=(modern?"planforge":engine) ||
       source.isEmpty() || obj["source"]!=source || obj["input_sha256"]!=QString::fromLatin1(digest.toHex()))
        throw std::invalid_argument("结果版本、来源或求解输入不匹配");
    auto bytes=QByteArray::fromBase64(obj["schedule_v1"].toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
    auto result=decodeSchedule(bytes);
    if(modern){
        auto metadata=obj.take("producer").toObject();
        result.producerBuild=metadata["build"].toString();
        static const QRegularExpression build("^[a-f0-9]{64}$");
        if(result.producerBuild.size()!=64 || !build.match(result.producerBuild).hasMatch() || metadata!=producer(result))
            throw std::invalid_argument("求解来源或预算不匹配");
    }
    if(!result.publishable() || result.legacy || result.stale || result.inputDigest!=digest) ||
       obj["status"]!=(result.status==ScheduleStatus::Feasible?"feasible":"partial") || obj.size()!=6 ||
       bytes.toBase64()!=obj["schedule_v1"].toString().toLatin1())
        throw std::invalid_argument("结果信封与载荷不符");
    return result;
}
}
