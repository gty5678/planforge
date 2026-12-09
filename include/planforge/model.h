#pragma once
#include <QDateTime>
#include <QTimeZone>
#include <QMap>
#include <QString>
#include <QVector>
#include <QSet>
#include <QStringList>
#include <optional>

namespace pf {
enum class CalendarType { Working, Elapsed };
enum class ActivityType { Construction, Logistics, Waiting, Inspection, Milestone };
enum class EventStatus { Derived, Pending, Planned, Occurred };
enum class LagCalendar { Workday, CalendarDay };
enum class SpatialOccupancy { Normal, Reduce, Close };
enum class ResourceType { Resource, Crew, Workface, Access, Equipment, Inspector };
enum class OptimizationGoal { Stable, Earliest, Continuity };
enum class ResourceLevelingMode { Delay, AllowOverload };
QString token(OptimizationGoal value);
QString token(ResourceLevelingMode value);
OptimizationGoal optimizationGoal(const QString &value);
ResourceLevelingMode resourceLevelingMode(const QString &value);
QString token(ResourceType value);
ResourceType resourceType(const QString &value);
struct Resource {
    int id = 0;
    QString name;
    ResourceType type = ResourceType::Resource;
    double capacity = 1;
    double demand = 1;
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
struct Span { QDateTime start; QDateTime finish; };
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
QString cleanTaskName(QString name);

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

    QString displayName(bool summary = false) const;
    bool needsSharedCrew() const { return crewRequired && !independentCrew; }
};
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
struct ScheduleResult {
    QMap<int, Span> dates;
    QMap<int, QString> pending;
    QMap<int, QString> reasons;
    QMap<int, int> crewAssignments;
    QSet<int> pendingTaskIds;
    QMap<int,QVector<Span>> productiveIntervals;
    bool isComplete() const { return pendingTaskIds.isEmpty(); }
};
struct ScheduleOptions {
    OptimizationGoal optimizationGoal = OptimizationGoal::Stable;
    QDate statusDate;
    std::optional<double> crewMaxDailyHours;
    int crewMaxConsecutiveDays = 0;
    ResourceLevelingMode resourceLevelingMode = ResourceLevelingMode::Delay;
};
// UTC is a storage-neutral civil clock here, not a conversion from local time.
inline QDateTime civil(QDate date, QTime time) { return QDateTime(date, time, QTimeZone::UTC); }
}
