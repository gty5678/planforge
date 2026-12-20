#pragma once
#include <QDateTime>
#include <QTimeZone>
#include <QMap>
#include <QString>
#include <QVector>
#include <QSet>
#include <QStringList>
#include <optional>
#include <atomic>
#include <functional>

namespace pf {
enum class CalendarType { Working, Elapsed };
enum class ActivityType { Construction, Logistics, Waiting, Inspection, Milestone };
enum class EventStatus { Derived, Pending, Planned, Occurred };
enum class LagCalendar { Workday, CalendarDay };
enum class SpatialOccupancy { Normal, Reduce, Close };
enum class ResourceType { Resource, Crew, Workface, Access, Equipment, Inspector };
enum class OccupancyMode { FullActivitySpan, ProductiveTime, StartPhase, FinishPhase, UntilReleaseEvent };
enum class OptimizationGoal { Stable, Earliest, Continuity };
enum class ResourceLevelingMode { Delay, AllowOverload };
QString token(OptimizationGoal value);
QString token(ResourceLevelingMode value);
OptimizationGoal optimizationGoal(const QString &value);
ResourceLevelingMode resourceLevelingMode(const QString &value);
QString token(ResourceType value);
ResourceType resourceType(const QString &value);
struct ResourceDefinition {
    int id = 0;
    QString name;
    ResourceType type = ResourceType::Resource;
    double capacity = 1;
    bool enabled = true;
    QStringList skills;
    QMap<QDate, bool> availabilityExceptions;
    std::optional<int> activationEventId;
    std::optional<int> deactivationEventId;
    std::optional<int> pathSegmentId;
    QDate availableFrom;
    QDate availableUntil;
    bool isWorkface = false;
    QString notes;
    QMap<QDate, int> dailyCapacity;
    bool servesAsWorkface() const {return type==ResourceType::Workface || (type==ResourceType::Access && isWorkface);}
};
struct ResourceRequirement {
    int resourceId=0;
    double demand=1;
    OccupancyMode occupancy=OccupancyMode::FullActivitySpan;
    int phaseMinutes=0;
    std::optional<int> releaseEventId;
};
// Joined row for display and resolved engine inputs.
struct Resource : ResourceDefinition {
    double demand=1;
    OccupancyMode occupancy=OccupancyMode::FullActivitySpan;
    int phaseMinutes=0;
    std::optional<int> releaseEventId;
    QDateTime releaseAt,activationAt;
    ResourceRequirement requirement() const {return {id,demand,occupancy,phaseMinutes,releaseEventId};}
};
struct Span { QDateTime start; QDateTime finish; bool operator==(const Span &) const = default; };
enum class SpaceFlag { HandedOver, Accessible, Restricted, Protected, Closed, Accepted };
struct SpaceRule {
    int spaceId=0;
    SpaceFlag flag=SpaceFlag::Accessible;
    bool value=true;
    int taskId=0;
    QDateTime confirmedAt;
};
struct Material {
    int id=0;
    QString name,unit;
    QDateTime openingAt;
    double openingStock=0;
};
enum class StockKind { Pending, Expected, Received, Consumed, Demand };
struct StockEntry {
    int materialId=0;
    StockKind kind=StockKind::Pending;
    double quantity=0;
    QString unit;
    QDateTime time;
    int taskId=0;
};
struct SiteConditions {
    QVector<SpaceRule> spaceChanges,spaceRequirements;
    QVector<Material> materials;
    QVector<StockEntry> stock;
};
QStringList spaceLabels();
enum class ExecutionStatus { Unknown, NotStarted, InProgress, Suspended, Completed, Cancelled };
enum class DurationMode { Fixed, QuantityDriven, Physical, Estimate };
constexpr bool usesProduction(DurationMode mode){
    return mode==DurationMode::QuantityDriven || mode==DurationMode::Estimate;
}
struct ProductionModel {
    DurationMode mode=DurationMode::Fixed;
    double quantity=0;
    QString unit;
    double unitsPerCrewHour=0;
    double efficiency=1;
};
struct ActivityExecution {
    ExecutionStatus status=ExecutionStatus::Unknown;
    QDateTime actualStart,actualFinish,resumeAt;
    std::optional<int> remainingDurationMinutes;
    std::optional<double> completedQuantity;
    QVector<Span> actualWorkIntervals;
    std::optional<int> actualCrewId;
    QMap<int,QVector<Span>> actualOccupancy;
    QMap<int,double> actualDemand;
    bool operator==(const ActivityExecution &) const = default;
    void validate(QDateTime boundary={}) const;
};
struct MaterialDelivery {
    int id = 0;
    QString name;
    QDateTime plannedArrival;
    double quantity = 1;
    QString unit;
    QString notes;
};
QString token(CalendarType value);
QString token(ActivityType value);
QString token(EventStatus value);
QString token(LagCalendar value);
QString token(SpatialOccupancy value);
CalendarType calendarType(const QString &value);
ActivityType activityType(const QString &value);
EventStatus eventStatus(const QString &value);
LagCalendar lagCalendar(const QString &value);
SpatialOccupancy spatialOccupancy(const QString &value);

enum class ModePolicy { Auto, Prefer, Locked };
struct ModeSelection {
    ModePolicy policy=ModePolicy::Auto;
    int method=0;
};
struct ExecutionMode {
    QString name,trade;
    std::optional<int> duration;
    std::optional<double> productivity,efficiency;
    QVector<ResourceRequirement> requirements;
};
struct Activity {
    int id = 0;
    QString name;
    int durationMinutes = 480;
    std::optional<int> parentId;
    CalendarType calendar = CalendarType::Working;
    ActivityType type = ActivityType::Construction;
    EventStatus eventStatus = EventStatus::Derived;
    QDateTime eventTime;
    QDateTime earliestStart;
    bool noisy = false;
    QString trade = QStringLiteral("杂工");
    QString notes;
    int priority = 50;
    int sortOrder = 0;
    std::optional<int> processTemplateId;
    std::optional<int> workTemplateStepId;
    std::optional<int> templateInstanceId;
    std::optional<int> routeTemplateId;
    SpatialOccupancy spatialOccupancy = SpatialOccupancy::Reduce;
    double trafficReduction = 1;
    bool crewRequired = false;
    QVector<Resource> resources;
    std::optional<Span> previousDates;
    std::optional<int> previousCrewId;
    std::optional<Resource> assignedCrew;
    std::optional<QVector<Span>> previousProductiveIntervals;
    bool manualOrder = false;
    bool independentCrew = false;
    ActivityExecution execution;
    ProductionModel production;
    OccupancyMode crewOccupancy=OccupancyMode::ProductiveTime;

    QVector<ResourceRequirement> requirements;
    QMap<int,ExecutionMode> methods;
    ModeSelection selection;
    int actualMethod=0,previousMethod=0;
    QString displayName(bool summary = false, const QMap<int,Resource> &pool = {}) const;
    enum class CrewPolicy { None, Independent, Shared };
    CrewPolicy crewPolicy() const {
        return independentCrew?CrewPolicy::Independent:crewRequired?CrewPolicy::Shared:CrewPolicy::None;
    }
    void setCrewPolicy(CrewPolicy policy){
        crewRequired=policy!=CrewPolicy::None;
        independentCrew=policy==CrewPolicy::Independent;
    }
    bool needsSharedCrew() const { return crewRequired && !independentCrew; }
};
Activity effectiveActivity(const Activity &task,int method,const QMap<int,Resource> &pool);
std::optional<int> forecastMinutes(const Activity &task);
// The successor can start after the predecessor finishes and the lag has elapsed.
struct Dependency {
    int predecessor = 0;
    int successor = 0;
    double lagDays = 0;
    LagCalendar calendar = LagCalendar::CalendarDay;
    QString category = QStringLiteral("process");
    int id = 0;
    QString sourceType = QStringLiteral("manual");
    std::optional<int> templateRelationId = std::nullopt;
    std::optional<int> workTemplateStepRelationId = std::nullopt;
};
enum class ScheduleStatus { Feasible, Partial, Infeasible, Diagnostic, Invalid, Cancelled };
struct ScheduleConflict {
    bool operator==(const ScheduleConflict &) const = default;
    QString code;
    int resourceId=0;
    QVector<int> blockers;
    Span window;
    int materialId=0;
    QDateTime releaseAt{},readyAt{};
    std::optional<double> required{},available{};
    QString source="forecast";
    bool binding=false;
    int spaceId=0;
    std::optional<SpaceFlag> flag{};
    std::optional<bool> state{};
    int eventId=0;
};
using CauseMap=QMap<int,QVector<ScheduleConflict>>;
struct TimelineEntry {
    bool operator==(const TimelineEntry &) const = default;
    QString kind,source;
    int entityId=0,taskId=0;
    QDateTime time;
    std::optional<double> quantity{};
    QString unit{};
    std::optional<SpaceFlag> flag{};
    std::optional<bool> state{};
};
struct ResourceUsage {
    bool operator==(const ResourceUsage &) const = default;
    Span window;
    double peak=0,loadHours=0,capacityHours=0;
    std::optional<double> utilization;
    int bindingCount=0;
};
struct ObjectiveValues {
    bool operator==(const ObjectiveValues &) const = default;
    int scheduled=0,pending=0,switches=0;
    qint64 pendingPenalty=0;
    bool locationProxy=false;
    QDateTime finish,subsetFinish;
    std::optional<qint64> startDeviationMs,finishDeviationMs,crewIdleMs,lateDays;
    std::optional<int> crewChanges;
};
struct OperatorStats {
    bool operator==(const OperatorStats &) const = default;
    int selected=0,verified=0,valid=0,improved=0,weight=100;
};
struct SearchInfo {
    bool operator==(const SearchInfo &) const = default;
    OptimizationGoal requested=OptimizationGoal::Stable,strategy=OptimizationGoal::Stable;
    int selectedCandidate=0;
    QString fallbackReason;
    bool fallback=false;
    int maxCandidates=0,repairDepth=0,horizonDays=0,timeoutMs=0;
    qint64 maxIterations=0,elapsedMs=0;
    std::optional<qint64> finishCostMs;
    QMap<int,CauseMap> attempts;
    // Earlier archives did not record conflict history truncation.
    bool historyKnown=true;
    qint64 droppedConflicts=0;
    // Runtime telemetry only.
    QString route,readyRule;
    QMap<QString,OperatorStats> operators;
    qint64 firstImprovementNs=-1;
    QDateTime processLowerBound;
    QMap<int,qint64> totalFloatMs;
    qint64 firstFeasibleNs=-1;
    int valid=0,duplicatesSkipped=0;
    qint64 searchNs=0,finalizeNs=0,iterations=0;
};
struct MethodParameters {
    int minutes=0;
    QString trade;
    double productivity=0,efficiency=1;
    bool operator==(const MethodParameters &) const = default;
};
struct ScheduleResult {
    bool operator==(const ScheduleResult &) const = default;
    QMap<int,MethodParameters> effectiveMethods;
    QMap<int,QDateTime> candidateFinishes;
    QMap<int,int> candidatePending;
    QMap<int,int> methods,actualMethods;
    QMap<int,QString> methodSources;
    QMap<int,QMap<int,int>> attemptedMethods;
    int combinations=0,preferences=0;
    ObjectiveValues objectives;
    SearchInfo search;
    CauseMap causes,hardIssues,factIssues;
    QVector<TimelineEntry> timeline;
    QMap<int,ResourceUsage> usage;
    QMap<int,QVector<int>> pendingRoots,downstream;
    QMap<int,int> remainingMinutes;
    QByteArray inputDigest;
    QString producerBuild; // Result envelope only. Empty for legacy v1.
    bool legacy=false,stale=false;

    ScheduleStatus status=ScheduleStatus::Feasible;
    QMap<int,QStringList> violations;
    QStringList siteTimeline;
    QMap<int,QMap<int,double>> reservations;
    QSet<int> impossible;
    QMap<int,ActivityExecution> actuals;
    QMap<int,Span> forecast;
    QMap<int,QMap<int,QVector<Span>>> occupancy;
    QMap<int,QStringList> historicalConflicts;
    QMap<int, Span> dates;
    QMap<int, QString> pending;
    QMap<int, QString> reasons;
    QMap<int, int> crewAssignments;
    QSet<int> pendingTaskIds;
    QMap<int,QVector<Span>> productiveIntervals;
    QMap<int,QVector<ScheduleConflict>> conflicts;
    QString termination;
    int candidates=0;
    int verified=0;
    bool isComplete() const { return status==ScheduleStatus::Feasible && pendingTaskIds.isEmpty(); }
    bool publishable() const {return status==ScheduleStatus::Feasible || status==ScheduleStatus::Partial;}
};
enum class SearchProfile { Legacy, Portfolio, Alns };
struct ScheduleOptions {
    OptimizationGoal optimizationGoal = OptimizationGoal::Stable;
    QDate statusDate;
    std::optional<double> crewMaxDailyHours;
    int crewMaxConsecutiveDays = 0;
    ResourceLevelingMode resourceLevelingMode = ResourceLevelingMode::Delay;
    const std::atomic_bool *cancelRequested=nullptr;
    int maxCandidates=32;
    int repairDepth=2;
    qint64 maxIterations=1000000000;
    int horizonDays=36600;
    int timeoutMs=0;
    QDate requiredFinish{};
    std::function<void(const char *,int,int)> progress;
    qint64 historyEntries=8192,historyBytes=4*1024*1024;
    SearchProfile profile=SearchProfile::Legacy;
    int searchSeed=42,stagnationLimit=128;
    bool adaptive=true;
    QString excludedOperator{};
};
// UTC is a storage-neutral civil clock here, not a conversion from local time.
inline QDateTime civil(QDate date, QTime time) { return QDateTime(date, time, QTimeZone::UTC); }
}
