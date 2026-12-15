#include "planforge/result_codec.h"
#include <QCryptographicHash>
#include <QDataStream>
#include <QIODevice>
#include <stdexcept>

namespace pf {
namespace {
// Each record declares its wire order once for both directions. Change the
// envelope version before changing any field order or enum representation.
constexpr quint32 version=1;
struct Writer {
    QDataStream &stream;
    template<typename T> void field(const T &v){stream<<v;}
    template<typename T> void field(const std::optional<T> &v){
        stream<<bool(v);
        if(v)field(*v);
    }
    template<typename... T> void operator()(const T &...values){(field(values),...);}
};
struct Reader {
    QDataStream &stream;
    template<typename T> void field(T &v){stream>>v;}
    template<typename T> void field(std::optional<T> &v){
        bool present=false;stream>>present;
        if(present)field(v.emplace());else v.reset();
    }
    template<typename... T> void operator()(T &...values){(field(values),...);}
};
}
#define RECORD(Type, ...) \
    QDataStream &operator<<(QDataStream &s,const Type &v){Writer{s}(__VA_ARGS__);return s;} \
    QDataStream &operator>>(QDataStream &s,Type &v){Reader{s}(__VA_ARGS__);return s;}

RECORD(Span,v.start,v.finish)
RECORD(ActivityExecution,v.status,v.actualStart,v.actualFinish,v.resumeAt,v.remainingDurationMinutes,
       v.completedQuantity,v.actualWorkIntervals,v.actualCrewId,v.actualOccupancy,v.actualDemand)
RECORD(ScheduleConflict,v.code,v.resourceId,v.blockers,v.window,v.materialId,v.releaseAt,v.readyAt,
       v.required,v.available,v.source,v.binding,v.spaceId,v.flag,v.state,v.eventId)
RECORD(TimelineEntry,v.kind,v.source,v.entityId,v.taskId,v.time,v.quantity,v.unit,v.flag,v.state)
RECORD(ResourceUsage,v.window,v.peak,v.loadHours,v.capacityHours,v.utilization,v.bindingCount)
RECORD(ObjectiveValues,v.scheduled,v.pending,v.switches,v.pendingPenalty,v.locationProxy,v.finish,
       v.subsetFinish,v.startDeviationMs,v.finishDeviationMs,v.crewIdleMs,v.lateDays,v.crewChanges)
RECORD(SearchInfo,v.requested,v.strategy,v.selectedCandidate,v.fallbackReason,v.fallback,v.maxCandidates,v.repairDepth,v.horizonDays,v.timeoutMs,
       v.maxIterations,v.elapsedMs,v.finishCostMs,v.attempts)
RECORD(ScheduleResult,v.status,v.violations,v.siteTimeline,v.reservations,v.impossible,v.actuals,v.forecast,
       v.occupancy,v.historicalConflicts,v.dates,v.pending,v.reasons,v.crewAssignments,v.pendingTaskIds,
       v.productiveIntervals,v.conflicts,v.termination,v.candidates,v.verified,v.objectives,v.search,
       v.causes,v.hardIssues,v.factIssues,v.timeline,v.usage,v.pendingRoots,v.downstream,v.remainingMinutes,
       v.inputDigest,v.legacy,v.stale)
#undef RECORD

QByteArray encodeSchedule(const ScheduleResult &result){
    QByteArray payload;
    QDataStream out(&payload,QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_6_0);
    out<<version<<result;
    if(out.status()!=QDataStream::Ok)throw std::runtime_error("排程版本编码失败");
    return QCryptographicHash::hash(payload,QCryptographicHash::Sha256)+payload;
}
ScheduleResult decodeSchedule(const QByteArray &bytes){
    auto payload=bytes.mid(32);
    if(bytes.left(32)!=QCryptographicHash::hash(payload,QCryptographicHash::Sha256))
        throw std::runtime_error("排程版本校验失败");
    QDataStream in(payload);
    in.setVersion(QDataStream::Qt_6_0);
    quint32 format=0;
    in>>format;
    if(format!=version)throw std::runtime_error("不支持的排程版本");
    ScheduleResult result;
    in>>result;
    if(in.status()!=QDataStream::Ok || !in.atEnd() || result.status<ScheduleStatus::Feasible || result.status>ScheduleStatus::Cancelled)
        throw std::runtime_error("排程版本数据损坏");
    return result;
}
}
