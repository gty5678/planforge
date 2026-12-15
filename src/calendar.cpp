#include "planforge/calendar.h"
#include <algorithm>
#include <stdexcept>
#include <cmath>

namespace pf {
QDate WorkCalendar::nextWorkingDay(QDate date,bool include) const {
    if(!date.isValid())throw std::invalid_argument("工作日期无效");
    if(!include)date=date.addDays(1);
    while(!isWorkingDay(date))date=date.addDays(1);
    return date;
}
QDate WorkCalendar::previousWorkingDay(QDate date,bool include) const {
    if(!date.isValid())throw std::invalid_argument("工作日期无效");
    if(!include)date=date.addDays(-1);
    while(!isWorkingDay(date))date=date.addDays(-1);
    return date;
}
QPair<QDate,QDate> WorkCalendar::finishFromStart(QDate start,int durationDays) const {
    auto actual=nextWorkingDay(start),finish=actual;
    for(int i=1;i<durationDays;++i)finish=nextWorkingDay(finish,false);
    return {actual,finish};
}
QDate WorkCalendar::startForFinish(QDate finish,int durationDays) const {
    auto start=previousWorkingDay(finish);
    for(int i=1;i<durationDays;++i)start=previousWorkingDay(start,false);
    return start;
}
int WorkCalendar::workingDaysBetween(QDate start,QDate finish) const {
    if(!start.isValid() || !finish.isValid())throw std::invalid_argument("工作日期范围无效");
    int count=0;for(auto day=start;day<=finish;day=day.addDays(1))count+=int(isWorkingDay(day));return count;
}
int WorkCalendar::naturalDaysBetween(QDate start,QDate finish) {
    if(!start.isValid() || !finish.isValid())throw std::invalid_argument("自然日期范围无效");
    return finish<start?0:int(start.daysTo(finish))+1;
}
double WorkCalendar::workHoursBetween(QDateTime start,QDateTime finish) const {
    qint64 milliseconds=0;for(const auto &span:intervals(start,finish))milliseconds+=span.start.msecsTo(span.finish);return milliseconds/3600000.0;
}
WorkCalendar WorkCalendar::limitedDailyHours(double maximumHours) const {
    validate();
    if (!std::isfinite(maximumHours)) throw std::invalid_argument("每日最大工时无效");
    WorkCalendar result=*this; result.sessions.clear();
    qint64 remaining=std::max(qint64(1),qRound64(std::max(0.01,maximumHours)*3600));
    for (const auto &[start,finish]:sessions) {
        if (remaining<=0) break;
        auto used=std::min(remaining,qint64(start.secsTo(finish)));
        result.sessions.append({start,start.addSecs(int(used))}); remaining-=used;
    }
    return result;
}
void WorkCalendar::validate() const {
    if (sessions.isEmpty()) throw std::invalid_argument("每天至少需要一个工作时段");
    QTime previous(0,0);
    for (const auto &[start, finish] : sessions) {
        if (!start.isValid() || !finish.isValid() || start >= finish || start < previous)
            throw std::invalid_argument("工作时段无效或重叠");
        previous = finish;
    }
}
bool WorkCalendar::isWorkingDay(QDate date) const {
    return exceptions.value(date, weekendWorking || date.dayOfWeek() <= 5);
}
int WorkCalendar::dailyMinutes() const {
    validate();
    int minutes = 0;
    for (const auto &[start, finish] : sessions) minutes += start.secsTo(finish) / 60;
    return minutes;
}
QDateTime WorkCalendar::nextWorkTime(QDateTime value) const {
    validate();
    if (!value.isValid()) throw std::invalid_argument("无效时间");
    for (int day = 0; day < 366000; ++day) {
        poll(value.date());
        if (isWorkingDay(value.date())) {
            for (const auto &[start, finish] : sessions) {
                auto begin = civil(value.date(), start);
                auto end = civil(value.date(), finish);
                if (value < begin) return begin;
                if (value < end) return value;
            }
        }
        value = civil(value.date().addDays(1), QTime(0,0));
    }
    throw std::runtime_error("工作日历超出搜索范围");
}
QDateTime WorkCalendar::addMinutes(QDateTime value, qint64 minutes) const {
    return addMilliseconds(value,minutes*60000);
}
QDateTime WorkCalendar::addMilliseconds(QDateTime value, qint64 milliseconds) const {
    if (milliseconds < 0) return subtractMilliseconds(value, -milliseconds);
    auto current = nextWorkTime(value);
    qint64 remaining = milliseconds;
    while (remaining > 0) {
        poll(current.date());
        for (const auto &[start, finish] : sessions) {
            if (current.time() >= start && current.time() < finish) {
                auto used = std::min(remaining, current.msecsTo(civil(current.date(), finish)));
                current = current.addMSecs(used);
                remaining -= used;
                break;
            }
        }
        if (remaining > 0) current = nextWorkTime(current);
    }
    return current;
}
QDateTime WorkCalendar::subtractMinutes(QDateTime current, qint64 minutes) const {
    return subtractMilliseconds(current,minutes*60000);
}
QDateTime WorkCalendar::subtractMilliseconds(QDateTime current, qint64 milliseconds) const {
    validate();
    if (milliseconds < 0) return addMilliseconds(current, -milliseconds);
    if (!current.isValid()) throw std::invalid_argument("无效时间");
    qint64 remaining = milliseconds;
    while (remaining > 0) {
        poll();
        bool usedSession = false;
        if (isWorkingDay(current.date())) {
            for (auto it = sessions.crbegin(); it != sessions.crend(); ++it) {
                auto begin = civil(current.date(), it->first);
                auto end = std::min(current, civil(current.date(), it->second));
                if (end > begin) {
                    auto used = std::min(remaining, begin.msecsTo(end));
                    current = end.addMSecs(-used);
                    remaining -= used;
                    usedSession = true;
                    break;
                }
            }
        }
        if (remaining > 0 && (!usedSession || current.time() <= sessions.first().first))
            current = civil(current.date().addDays(-1), sessions.last().second);
    }
    return current;
}
QVector<Span> WorkCalendar::intervals(QDateTime start, QDateTime finish) const {
    validate();
    QVector<Span> result;
    for (auto date = start.date(); date <= finish.date(); date = date.addDays(1)) {
        poll();
        if (!isWorkingDay(date)) continue;
        for (const auto &[a,b] : sessions) {
            auto left = std::max(start, civil(date,a));
            auto right = std::min(finish, civil(date,b));
            if (left < right) result.append({left,right});
        }
    }
    return result;
}
}
