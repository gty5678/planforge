#pragma once
#include "calendar.h"
#include <set>
#include <tuple>
namespace pf {
struct ScheduleModel {
    QVector<Activity> tasks;
    QVector<Dependency> dependencies;
    QDateTime projectStart;
    WorkCalendar calendar{};
    std::optional<QVector<Resource>> availableResources = std::nullopt;
    SiteConditions site{};
};
class SchedulingEngine {
public:
    static ScheduleModel normalize(ScheduleModel model,const ScheduleOptions &options={});
    static void validate(const ScheduleModel &model,const ScheduleOptions &options,ScheduleResult &result);
    static ScheduleResult calculate(const ScheduleModel &model,const ScheduleOptions &options = {});
    static ScheduleResult calculate(const QVector<Activity> &tasks,
        const QVector<Dependency> &dependencies, QDateTime projectStart,
        const WorkCalendar &calendar = {},
        const std::optional<QVector<Resource>> &availableResources = std::nullopt,
        const ScheduleOptions &options = {});
};
using ControlLink=std::tuple<int,int,QString>;
struct CriticalPathResult {
    QSet<int> taskIds;
    std::set<std::pair<int,int>> processLinks;
    std::set<ControlLink> drivingLinks;
};
CriticalPathResult criticalPath(const QVector<Activity> &tasks,const QVector<Dependency> &dependencies,
    const ScheduleResult &schedule,const WorkCalendar &calendar = {},std::optional<double> crewMaxDailyHours = std::nullopt);
CriticalPathResult criticalPath(const ScheduleModel &model,const ScheduleResult &schedule,const ScheduleOptions &options={});
struct CrewWorkInterval {
    int taskId;
    QString taskName;
    ActivityType taskType;
    QString location;
    Span dates;
    double hours;
};
QVector<CrewWorkInterval> crewPlannedWorkIntervals(const QVector<Activity> &tasks,const ScheduleResult &schedule,
    const Resource &crew,const WorkCalendar &calendar,int maxConsecutiveDays = 0);
inline QVector<CrewWorkInterval> crewActualWorkIntervals(const QVector<Activity> &tasks,const ScheduleResult &schedule,
    const Resource &crew,const WorkCalendar &calendar,int limit=0) {
    return crewPlannedWorkIntervals(tasks,schedule,crew,calendar,limit);
}
}
