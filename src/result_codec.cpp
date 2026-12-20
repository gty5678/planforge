#include "planforge/result_codec.h"
#include <QCryptographicHash>
#include <QDataStream>
#include <QIODevice>
#include <QtEndian>
#include <stdexcept>

namespace pf {
namespace {
// Each record declares its wire order once for both directions. Change the
// envelope version before changing any field order or enum representation.
constexpr quint32 version=3;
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
    quint32 remaining=2000000;
    quint32 count(){
        quint32 n=0;
        stream>>n;
        if(stream.status()!=QDataStream::Ok || n>remaining || n>stream.device()->bytesAvailable())
            throw std::invalid_argument("排程集合计数异常或超限");
        remaining-=n;
        return n;
    }
    template<typename T> void field(T &v){
        if constexpr(requires {readRecord(*this,v);})readRecord(*this,v);
        else stream>>v;
    }
    void checkLength(){
        // Qt_6_0 encodes byte lengths as big-endian quint32, including QString.
        auto *device=stream.device();
        auto header=device->peek(4);
        if(header.size()!=4)throw std::invalid_argument("排程字段长度缺失");
        const auto length=qFromBigEndian<quint32>(header.constData());
        if(length!=0xffffffff && length>device->bytesAvailable()-4)
            throw std::invalid_argument("排程字段长度越界");
    }
    void field(QString &value){checkLength();stream>>value;}
    void field(QByteArray &value){checkLength();stream>>value;}
    template<typename T> void field(QList<T> &values){
        for(auto n=count();n;--n)field(values.emplaceBack());
    }
    void field(QSet<int> &values){
        for(auto n=count();n;--n){
            int key=0;
            field(key);
            values.insert(key);
        }
    }
    template<typename T> void field(QMap<int,T> &values){
        for(auto n=count();n;--n){
            int key=0;
            field(key);
            if(values.contains(key))throw std::invalid_argument("排程键重复");
            field(values[key]);
        }
    }
    template<typename T> void field(std::optional<T> &v){
        bool present=false;stream>>present;
        if(present)field(v.emplace());else v.reset();
    }
    template<typename... T> void operator()(T &...values){(field(values),...);}
};
}
#define RECORD(Type, ...) \
    QDataStream &operator<<(QDataStream &s,const Type &v){Writer{s}(__VA_ARGS__);return s;} \
    void readRecord(Reader &reader,Type &v){reader(__VA_ARGS__);}

RECORD(MethodParameters,v.minutes,v.trade,v.productivity,v.efficiency)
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

// V3 stores each distinct winning constraint once. References preserve task
// membership, order and multiplicity. The wire key includes every field.
QByteArray encodeSchedule(const ScheduleResult &result){
    QByteArray payload;
    QDataStream out(&payload,QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_6_0);
    auto base=result;
    base.causes.clear();
    out<<version<<base;
    Writer{out}(result.methods,result.actualMethods,result.methodSources,result.attemptedMethods,result.combinations,result.preferences,
        result.effectiveMethods,result.candidateFinishes,result.candidatePending,result.search.historyKnown,result.search.droppedConflicts);
    QHash<QByteArray,int> index;
    QVector<ScheduleConflict> dictionary;
    QMap<int,QVector<int>> refs;
    QByteArray key;
    QDataStream record(&key,QIODevice::WriteOnly);
    record.setVersion(out.version());
    for(auto [task,list]:result.causes.asKeyValueRange()){
        auto &ids=refs[task];
        ids.reserve(list.size());
        for(const auto &cause:list){
            record.device()->seek(0);
            record<<cause;
            key.truncate(record.device()->pos());
            if(record.status()!=QDataStream::Ok)throw std::runtime_error("约束编码失败");
            auto it=index.constFind(key);
            if(it==index.cend()){
                int id=int(dictionary.size());
                index.insert(key,id);
                dictionary.append(cause);
                ids.append(id);
            }else ids.append(it.value());
        }
    }
    out<<dictionary<<refs;
    if(out.status()!=QDataStream::Ok)throw std::runtime_error("排程版本编码失败");
    return QCryptographicHash::hash(payload,QCryptographicHash::Sha256)+payload;
}
ScheduleResult decodeSchedule(const QByteArray &bytes){
    if(bytes.size()>maxScheduleBytes)throw std::invalid_argument("排程载荷超限");
    auto payload=bytes.mid(32);
    if(bytes.left(32)!=QCryptographicHash::hash(payload,QCryptographicHash::Sha256))
        throw std::runtime_error("排程版本校验失败");
    QDataStream in(payload);
    in.setVersion(QDataStream::Qt_6_0);
    quint32 format=0;
    in>>format;
    if(format<1 || format>version)throw std::runtime_error("不支持的排程版本");
    ScheduleResult result;
    Reader reader{in};
    reader.field(result);
    if(format>=2)reader(result.methods,result.actualMethods,result.methodSources,result.attemptedMethods,result.combinations,result.preferences,
        result.effectiveMethods,result.candidateFinishes,result.candidatePending);
    if(format==3){
        QVector<ScheduleConflict> dictionary;
        QMap<int,QVector<int>> refs;
        reader(result.search.historyKnown,result.search.droppedConflicts,dictionary,refs);
        if(!result.causes.isEmpty() || result.search.droppedConflicts<0 ||
           (!result.search.historyKnown && result.search.droppedConflicts))
            throw std::invalid_argument("排程约束元数据无效");
        for(auto [task,ids]:std::as_const(refs).asKeyValueRange()){
            auto &list=result.causes[task];
            list.reserve(ids.size());
            for(int id:ids){
                if(id<0 || id>=dictionary.size())throw std::invalid_argument("排程约束引用越界");
                const auto &cause=dictionary.at(id);
                if(cause.blockers.size()>reader.remaining)throw std::invalid_argument("排程阻塞集合超限");
                reader.remaining-=quint32(cause.blockers.size());
                list.append(cause);
            }
        }
    }else result.search.historyKnown=false;
    if(in.status()!=QDataStream::Ok || !in.atEnd() || result.status<ScheduleStatus::Feasible || result.status>ScheduleStatus::Cancelled)
        throw std::runtime_error("排程版本数据损坏");
    return result;
}

QByteArray checkedSchedule(const ScheduleResult &result){
    auto bytes=encodeSchedule(result);
    auto restored=decodeSchedule(bytes);
    // The envelope carries producerBuild. Search instrumentation is transient.
    auto expected=result;
    expected.producerBuild.clear();
    auto &s=expected.search;
    s.route.clear();
    s.readyRule.clear();
    s.processLowerBound={};
    s.totalFloatMs.clear();
    s.operators.clear();
    s.firstImprovementNs=-1;
    s.firstFeasibleNs=-1;
    s.valid=s.duplicatesSkipped=0;
    s.searchNs=s.finalizeNs=s.iterations=0;
    if(restored!=expected)throw std::runtime_error("排程回读不一致，无法保存");
    return bytes;
}
}
