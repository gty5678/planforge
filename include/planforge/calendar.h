#pragma once
#include "model.h"
#include <functional>

namespace pf {
class WorkCalendar {
public:
    QVector<QPair<QTime, QTime>> sessions{{QTime(8,0), QTime(12,0)}, {QTime(13,0), QTime(17,0)}};
    QMap<QDate, bool> exceptions;
    bool weekendWorking = false;
    bool ignoreNoiseRestrictions = false;
    // Set only on a private calendar copy during search.
    std::function<void(QDate)> checkpoint;
    void poll(QDate date={}) const {if(checkpoint)checkpoint(date);}
    void validate() const;
    bool isWorkingDay(QDate date) const;
    int dailyMinutes() const;
    QDateTime nextWorkTime(QDateTime value) const;
    QDateTime addMinutes(QDateTime value, qint64 minutes) const;
    QDateTime subtractMinutes(QDateTime value, qint64 minutes) const;
    QDateTime addMilliseconds(QDateTime value, qint64 milliseconds) const;
    QDateTime subtractMilliseconds(QDateTime value, qint64 milliseconds) const;
    QVector<Span> intervals(QDateTime start, QDateTime finish) const;
    // Whole seconds, rounded down so the effective limit never exceeds the request.
    static qint64 dailyLimitSeconds(double maximumHours);
    WorkCalendar limitedDailyHours(double maximumHours) const;
    static QVector<QPair<QTime,QTime>> parseSessions(QString value);
    QDate nextWorkingDay(QDate date,bool include = true) const;
    QDate previousWorkingDay(QDate date,bool include = true) const;
    QPair<QDate,QDate> finishFromStart(QDate start,int durationDays) const;
    QDate startForFinish(QDate finish,int durationDays) const;
    int workingDaysBetween(QDate start,QDate finish) const;
    static int naturalDaysBetween(QDate start,QDate finish);
    double workHoursBetween(QDateTime start,QDateTime finish) const;
};
}
