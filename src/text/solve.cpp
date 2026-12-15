#include "planforge/text/pfl.h"
#include "planforge/result_codec.h"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <stdexcept>

namespace pf::text {
namespace {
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
ScheduleResult solve(const Input &input){
    auto result=SchedulingEngine::calculate(input.model,input.options);
    result.inputDigest=fingerprint(input);
    return result;
}
QByteArray resultFile(const ScheduleResult &result,const QString &source){
    if(!result.publishable() || result.stale || result.legacy || result.inputDigest.size()!=32 || source.isEmpty())
        throw std::invalid_argument("排程结果不可发布");
    QJsonObject envelope{{"result_schema_version",1},{"engine",engine},{"source",source},
        {"input_sha256",QString::fromLatin1(result.inputDigest.toHex())},
        {"status",result.status==ScheduleStatus::Feasible?"feasible":"partial"},
        {"schedule_v1",QString::fromLatin1(encodeSchedule(result).toBase64())}};
    return QJsonDocument(envelope).toJson();
}
ScheduleResult readResult(const QByteArray &data,const Input &input,const QString &source){
    auto obj=QJsonDocument::fromJson(data).object();
    if(obj["result_schema_version"]!=1 || obj["engine"]!=engine || obj["source"]!=source ||
        obj["input_sha256"]!=QString::fromLatin1(fingerprint(input).toHex()))
        throw std::invalid_argument("结果版本、来源或求解输入不匹配");
    auto bytes=QByteArray::fromBase64(obj["schedule_v1"].toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
    auto result=decodeSchedule(bytes);
    if(!result.publishable() || result.legacy || result.stale || result.inputDigest!=fingerprint(input) ||
       obj["status"]!=(result.status==ScheduleStatus::Feasible?"feasible":"partial") || obj.size()!=6 ||
       bytes.toBase64()!=obj["schedule_v1"].toString().toLatin1())
        throw std::invalid_argument("结果信封与载荷不符");
    return result;
}
}
