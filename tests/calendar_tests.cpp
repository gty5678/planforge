#include <QtTest>
#include "planforge/project_settings.h"
#include "planforge/scheduler.h"
using namespace pf;
class CalendarTests:public QObject {
    Q_OBJECT
private slots:
    void progressiveCalendar(){
        WorkCalendar calendar;
        auto friday=civil(QDate(2026,12,11),QTime(16,0));
        QCOMPARE(calendar.addMinutes(friday,120),civil(QDate(2026,12,14),QTime(9,0)));
        QCOMPARE(calendar.dailyMinutes(),480);
        auto monday=civil(QDate(2026,12,7),QTime(8,0));
        QCOMPARE(calendar.addMinutes(monday,480),civil(monday.date(),QTime(17,0)));
    }
    void physicalRemainderStartsOnClosedDataDate(){
        ProjectSettings settings;settings.statusDate=QDate(2026,11,8);settings.workSessions="07:30-12:00,13:00-17:00";
        auto calendar=settings.calendar();auto start=civil(settings.statusDate.addDays(-3),QTime(7,30));
        Activity work;work.id=1;work.production.mode=DurationMode::Physical;work.execution.status=ExecutionStatus::InProgress;
        work.execution.actualStart=start;work.execution.remainingDurationMinutes=90;
        auto result=SchedulingEngine::calculate({work},{},start,calendar,std::nullopt,settings.scheduleOptions());
        QCOMPARE(result.forecast[1].finish,civil(settings.statusDate,QTime(9,0)));
    }
    void fractionalWaitCrossesLunchAndCanBeSubtractedExactly() {
        WorkCalendar calendar;auto start=civil(QDate(2026,11,2),QTime(11,59,40));auto finish=calendar.addMilliseconds(start,28800);
        QCOMPARE(finish,civil(QDate(2026,11,2),QTime(13,0,8,800)));QCOMPARE(calendar.subtractMilliseconds(finish,28800),start);
        auto fractional=civil(QDate(2026,11,2),QTime(11,59,40,800));auto minuteLater=calendar.addMinutes(fractional,1);QCOMPARE(minuteLater,civil(QDate(2026,11,2),QTime(13,0,40,800)));QCOMPARE(calendar.subtractMinutes(minuteLater,1),fractional);
        QCOMPARE(calendar.workHoursBetween(start,finish),28800.0/3600000.0);
    }
    void customDailySessionsChangeProductiveTime() {
        WorkCalendar c;c.sessions=WorkCalendar::parseSessions("06:00-10:00,14:00-18:00");
        auto start=c.nextWorkTime(civil(QDate(2026,9,7),QTime(5,0)));
        QCOMPARE(start,civil(QDate(2026,9,7),QTime(6,0)));QCOMPARE(c.addMinutes(start,c.dailyMinutes()),civil(QDate(2026,9,7),QTime(18,0)));
    }
    void overtimeSettingsExtendSessionsAndEnableHoliday() {
        ProjectSettings p;p.overtimeLunch=true;p.overtimeNight=true;p.overtimeHoliday=true;
        auto c=p.calendar({{QDate(2026,10,1),false}});QVERIFY(c.isWorkingDay(QDate(2026,10,1)));
        QCOMPARE(c.sessions,(QVector<QPair<QTime,QTime>>{{QTime(8,0),QTime(17,0)},{QTime(17,0),QTime(22,0)}}));
    }
    void weekendsAreSkipped() {WorkCalendar c;QCOMPARE(c.finishFromStart(QDate(2026,9,4),2),qMakePair(QDate(2026,9,4),QDate(2026,9,7)));QCOMPARE(c.startForFinish(QDate(2026,9,7),2),QDate(2026,9,4));}
    void weekendsCanBeWorkingDays() {WorkCalendar c;c.weekendWorking=true;QCOMPARE(c.finishFromStart(QDate(2026,9,4),2).second,QDate(2026,9,5));}
    void exceptionOverridesWorkingWeekend() {WorkCalendar c;c.weekendWorking=true;c.exceptions[QDate(2026,9,5)]=false;QCOMPARE(c.finishFromStart(QDate(2026,9,4),2).second,QDate(2026,9,6));}
    void holidayAndMakeupWorkdayExceptions() {WorkCalendar c;c.exceptions={{QDate(2026,9,7),false},{QDate(2026,9,5),true}};QVERIFY(!c.isWorkingDay(QDate(2026,9,7)));QVERIFY(c.isWorkingDay(QDate(2026,9,5)));}
    void workingDaysBetweenUsesRealCalendar() {WorkCalendar c;QCOMPARE(c.workingDaysBetween(QDate(2026,9,7),QDate(2026,9,18)),10);}
    void naturalDaysIncludeWeekendAndBothEndDates() {QCOMPARE(WorkCalendar::naturalDaysBetween(QDate(2026,9,4),QDate(2026,9,7)),4);QCOMPARE(WorkCalendar::naturalDaysBetween(QDate(2026,9,7),QDate(2026,9,7)),1);}
    void workHoursBetweenUsesCalculatedSpan() {WorkCalendar c;QCOMPARE(c.workHoursBetween(civil(QDate(2026,9,4),QTime(13,0)),civil(QDate(2026,9,7),QTime(12,0))),8);}
    void workHoursRespectWorkingWeekends() {WorkCalendar c;c.weekendWorking=true;QCOMPARE(c.workHoursBetween(civil(QDate(2026,9,4),QTime(8,0)),civil(QDate(2026,9,6),QTime(17,0))),24);}
    void workIntervalsExcludeLunchNightsAndWeekends() {
        WorkCalendar c;auto spans=c.intervals(civil(QDate(2026,9,4),QTime(8,0)),civil(QDate(2026,9,7),QTime(17,0)));QCOMPARE(spans.size(),4);
        QCOMPARE(spans[0].start,civil(QDate(2026,9,4),QTime(8,0)));QCOMPARE(spans[0].finish,civil(QDate(2026,9,4),QTime(12,0)));
        QCOMPARE(spans[1].start,civil(QDate(2026,9,4),QTime(13,0)));QCOMPARE(spans[1].finish,civil(QDate(2026,9,4),QTime(17,0)));
        QCOMPARE(spans[2].start,civil(QDate(2026,9,7),QTime(8,0)));QCOMPARE(spans[2].finish,civil(QDate(2026,9,7),QTime(12,0)));
        QCOMPARE(spans[3].start,civil(QDate(2026,9,7),QTime(13,0)));QCOMPARE(spans[3].finish,civil(QDate(2026,9,7),QTime(17,0)));
    }
};
QTEST_GUILESS_MAIN(CalendarTests)
#include "calendar_tests.moc"
