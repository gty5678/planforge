#include "planforge/calendar.h"
#include <algorithm>
#include <stdexcept>
#include <cmath>

namespace pf {
QDate WorkCalendar::nextWorkingDay(QDate date,bool include) const {
    if(!date.isValid())throw std::invalid_argument("工作日期无效");
    if(!include){
        date=date.addDays(1);
        if(!date.isValid())throw std::runtime_error("工作日历超出可表示日期范围");
    }
    while(!isWorkingDay(date)){
        poll(date);
        date=date.addDays(1);
        if(!date.isValid())throw std::runtime_error("工作日历超出可表示日期范围");
    }
    return date;
}
QDate WorkCalendar::previousWorkingDay(QDate date,bool include) const {
    if(!date.isValid())throw std::invalid_argument("工作日期无效");
    if(!include){
        date=date.addDays(-1);
        if(!date.isValid())throw std::runtime_error("工作日历超出可表示日期范围");
    }
    while(!isWorkingDay(date)){
        poll(date);
        date=date.addDays(-1);
        if(!date.isValid())throw std::runtime_error("工作日历超出可表示日期范围");
    }
    return date;
}
QPair<QDate,QDate> WorkCalendar::finishFromStart(QDate start,int durationDays) const {
    if(durationDays<=0)throw std::invalid_argument("持续工作日须为正");
    auto actual=nextWorkingDay(start),finish=actual;
    for(int i=1;i<durationDays;++i){poll(finish);finish=nextWorkingDay(finish,false);}
    return {actual,finish};
}
QDate WorkCalendar::startForFinish(QDate finish,int durationDays) const {
    if(durationDays<=0)throw std::invalid_argument("持续工作日须为正");
    auto start=previousWorkingDay(finish);
    for(int i=1;i<durationDays;++i){poll(start);start=previousWorkingDay(start,false);}
    return start;
}
int WorkCalendar::workingDaysBetween(QDate start,QDate finish) const {
    if(!start.isValid() || !finish.isValid())throw std::invalid_argument("工作日期范围无效");
    int count=0;
    for(auto day=start;day.isValid() && day<=finish;){
        poll(day);
        count+=int(isWorkingDay(day));
        if(day==finish)break;
        day=day.addDays(1);
    }
    return count;
}
int WorkCalendar::naturalDaysBetween(QDate start,QDate finish) {
    if(!start.isValid() || !finish.isValid())throw std::invalid_argument("自然日期范围无效");
    return finish<start?0:int(start.daysTo(finish))+1;
}
double WorkCalendar::workHoursBetween(QDateTime start,QDateTime finish) const {
    qint64 milliseconds=0;for(const auto &span:intervals(start,finish))milliseconds+=span.start.msecsTo(span.finish);return milliseconds/3600000.0;
}
qint64 WorkCalendar::dailyLimitSeconds(double maximumHours) {
    if (!std::isfinite(maximumHours) || maximumHours<=0 || maximumHours>24)
        throw std::invalid_argument("每日最大工时无效");
    long double seconds=static_cast<long double>(maximumHours)*3600.0L;
    long double nearest=std::round(seconds);
    // Decimal inputs such as 4.5 are binary approximations; only snap values
    // within floating-point noise, never across a real fractional second.
    if (std::fabs(seconds-nearest)<=1e-9L) seconds=nearest;
    auto whole=static_cast<qint64>(std::floor(seconds));
    if (whole<1) throw std::invalid_argument("每日最大工时低于 1 秒的可表示精度");
    return whole;
}
WorkCalendar WorkCalendar::limitedDailyHours(double maximumHours) const {
    validate();
    auto remaining=dailyLimitSeconds(maximumHours);
    WorkCalendar result=*this; result.sessions.clear();
    for (const auto &[start,finish]:sessions) {
        if (remaining<=0) break;
        auto used=std::min(remaining,qint64(start.msecsTo(finish)/1000));
        if(used<=0)continue;
        result.sessions.append({start,start.addSecs(int(used))}); remaining-=used;
    }
    if(result.sessions.isEmpty())throw std::invalid_argument("每日工作时段不足以形成有效工时");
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
        const auto next=value.date().addDays(1);
        if(!next.isValid()) throw std::runtime_error("工作日历超出搜索范围");
        value = civil(next, QTime(0,0));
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
        if (remaining > 0 && (!usedSession || current.time() <= sessions.first().first)){
            const auto previous=current.date().addDays(-1);
            if(!previous.isValid()) throw std::runtime_error("工作日历超出可表示日期范围");
            current = civil(previous, sessions.last().second);
        }
    }
    return current;
}
QVector<Span> WorkCalendar::intervals(QDateTime start, QDateTime finish) const {
    validate();
    if(!start.isValid() || !finish.isValid() || finish<start)throw std::invalid_argument("无效时间范围");
    QVector<Span> result;
    for (auto date = start.date(); date.isValid() && date <= finish.date(); ) {
        poll(date);
        if (isWorkingDay(date)) {
            for (const auto &[a,b] : sessions) {
                auto left = std::max(start, civil(date,a));
                auto right = std::min(finish, civil(date,b));
                if (left < right) result.append({left,right});
            }
        }
        if(date==finish.date())break;
        date=date.addDays(1);
    }
    return result;
}
}
