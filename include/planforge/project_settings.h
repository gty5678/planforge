#pragma once
#include "calendar.h"

namespace pf {
struct ProjectSettings {
    QString planName=QStringLiteral("工程进度计划");
    QDate projectStart=QDate::currentDate();
    bool weekendWorking=false;
    bool ignoreNoiseRestrictions=false;
    QString workSessions=QStringLiteral("08:00-12:00,13:00-17:00");
    QDate requiredFinish;
    QDate statusDate;
    OptimizationGoal optimizationGoal=OptimizationGoal::Stable;
    bool overtimeLunch=false;
    bool overtimeNight=false;
    bool overtimeHoliday=false;
    double crewMaxDailyHours=8;
    int crewMaxConsecutiveDays=0;
    ResourceLevelingMode resourceLevelingMode=ResourceLevelingMode::Delay;
    bool autoRecalculate=true;
    WorkCalendar calendar(const QMap<QDate,bool> &exceptions = {}) const;
    ScheduleOptions scheduleOptions() const;
};
struct CalendarException {QDate date;bool working;QString name;std::optional<int> capacity = std::nullopt;};
struct TradeDefinition {QString name;QString color;int sortOrder=0;};
}
