#include "planforge/project_settings.h"
#include <algorithm>
#include <stdexcept>

namespace pf {
QVector<QPair<QTime,QTime>> WorkCalendar::parseSessions(QString value) {
    if(value.isEmpty())value=QStringLiteral("08:00-12:00,13:00-17:00");
    value.replace(QChar(0xff1b),',');value.replace(QChar(0xff0c),',');
    QVector<QPair<QTime,QTime>> result;
    for(const auto &part:value.split(',',Qt::SkipEmptyParts)) {
        if(part.trimmed().isEmpty())continue;
        auto times=part.trimmed().split('-');
        if(times.size()!=2)throw std::invalid_argument("工作时段格式应为 08:00-12:00,13:00-17:00");
        QTime start=QTime::fromString(times[0].trimmed(),Qt::ISODate),finish=QTime::fromString(times[1].trimmed(),Qt::ISODate);
        if(!start.isValid() || !finish.isValid())throw std::invalid_argument("工作时段时间无效");
        result.append({start,finish});
    }
    std::sort(result.begin(),result.end());
    if(result.isEmpty())throw std::invalid_argument("每天至少需要一个工作时段");
    return result;
}
WorkCalendar ProjectSettings::calendar(const QMap<QDate,bool> &exceptions) const {
    WorkCalendar c;c.exceptions=exceptions;c.weekendWorking=weekendWorking;c.ignoreNoiseRestrictions=ignoreNoiseRestrictions;
    if(overtimeHoliday)for(auto it=c.exceptions.begin();it!=c.exceptions.end();) {if(!it.value())it=c.exceptions.erase(it);else ++it;}
    c.sessions=WorkCalendar::parseSessions(workSessions);
    if(overtimeLunch && c.sessions.size()>1)c.sessions={{c.sessions.first().first,c.sessions.last().second}};
    if(overtimeNight && c.sessions.last().second<QTime(22,0))c.sessions.append({c.sessions.last().second,QTime(22,0)});
    c.validate();return c;
}
ScheduleOptions ProjectSettings::scheduleOptions() const {
    ScheduleOptions options;options.optimizationGoal=optimizationGoal;options.statusDate=statusDate;options.requiredFinish=requiredFinish;options.crewMaxDailyHours=crewMaxDailyHours;
    options.crewMaxConsecutiveDays=crewMaxConsecutiveDays;options.resourceLevelingMode=resourceLevelingMode;return options;
}
}
