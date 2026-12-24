#include <QtTest>
#include "../src/constraint_math.h"
#include <limits>
#include <algorithm>
#include <climits>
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

    void elapsedRootKeepsRawProjectStartOnWeekend(){
        const auto saturday=civil(QDate(2026,12,26),QTime(8,0));
        Activity wait;wait.id=1;wait.type=ActivityType::Waiting;wait.calendar=CalendarType::Elapsed;wait.durationMinutes=1440;
        ScheduleModel m{{wait},{},saturday};
        auto result=SchedulingEngine::calculate(m);
        QVERIFY(result.isComplete());
        QCOMPARE(result.dates[1].start,saturday);
        QCOMPARE(result.dates[1].finish,saturday.addSecs(24*3600));
        SchedulingEngine::validate(m,{},result);
        QVERIFY2(result.violations.isEmpty(),qPrintable(result.violations.value(1).join(";")));
        QVERIFY(std::any_of(result.causes[1].cbegin(),result.causes[1].cend(),[&](const ScheduleConflict &c){
            return c.code=="PROJECT_START" && c.readyAt==saturday;
        }));
        Activity work;work.id=2;work.type=ActivityType::Waiting;work.durationMinutes=60;
        ScheduleModel working{{work},{},saturday};
        auto aligned=SchedulingEngine::calculate(working);
        QVERIFY(aligned.isComplete());
        QCOMPARE(aligned.dates[2].start,civil(QDate(2026,12,28),QTime(8,0)));
        QCOMPARE(aligned.dates[2].finish,civil(QDate(2026,12,28),QTime(9,0)));
        // A natural task with a shared crew still has to fit the crew calendar.
        Resource crew;crew.id=3;crew.type=ResourceType::Crew;crew.skills={"杂工"};
        Activity crewWait=wait;crewWait.id=4;crewWait.durationMinutes=60;crewWait.crewRequired=true;
        ScheduleModel crewed{{crewWait},{},saturday,{},QVector<Resource>{crew}};
        auto crewResult=SchedulingEngine::calculate(crewed);
        QVERIFY(crewResult.isComplete());
        QCOMPARE(crewResult.dates[4].start,civil(QDate(2026,12,28),QTime(8,0)));
        QCOMPARE(crewResult.dates[4].finish,civil(QDate(2026,12,28),QTime(9,0)));
        // A noisy natural task is governed by the working calendar.
        auto noisy=wait;noisy.id=5;noisy.durationMinutes=60;noisy.noisy=true;
        auto noisyResult=SchedulingEngine::calculate(ScheduleModel{{noisy},{},saturday});
        QCOMPARE(noisyResult.dates[5].start,civil(QDate(2026,12,28),QTime(8,0)));
        // The validator rejects an elapsed task that starts before the project origin.
        auto forged=result;
        forged.dates[1].start=saturday.addDays(-1);forged.dates[1].finish=forged.dates[1].start.addSecs(24*3600);
        forged.forecast[1]=forged.dates[1];
        SchedulingEngine::validate(m,{},forged);
        QVERIFY(std::any_of(forged.hardIssues.value(1).cbegin(),forged.hardIssues.value(1).cend(),
            [](const ScheduleConflict &c){return c.code=="BEFORE_PROJECT";}));
        QVERIFY(!forged.publishable());
    }
    void crewDailyLimitPrecision(){
        QCOMPARE(WorkCalendar::dailyLimitSeconds(8),qint64(8*3600));
        QCOMPARE(WorkCalendar::dailyLimitSeconds(4.5),qint64(16200));
        QCOMPARE(WorkCalendar::dailyLimitSeconds(0.01),qint64(36));
        QCOMPARE(WorkCalendar::dailyLimitSeconds(0.001),qint64(3)); // floor, never raised to 36s
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,WorkCalendar::dailyLimitSeconds(0));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,WorkCalendar::dailyLimitSeconds(-1));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,WorkCalendar::dailyLimitSeconds(24.0001));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,WorkCalendar::dailyLimitSeconds(std::numeric_limits<double>::quiet_NaN()));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,WorkCalendar::dailyLimitSeconds(std::numeric_limits<double>::infinity()));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,WorkCalendar::dailyLimitSeconds(0.0001)); // 0.36s below 1s precision
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,WorkCalendar::dailyLimitSeconds(0.0002777777)); // just below 1s
        WorkCalendar c;
        auto full=c.limitedDailyHours(8);
        QCOMPARE(full.sessions,c.sessions);
        auto half=c.limitedDailyHours(4.5);
        QCOMPARE(half.sessions.size(),2);
        QCOMPARE(half.sessions[0].first,QTime(8,0));QCOMPARE(half.sessions[0].second,QTime(12,0));
        QCOMPARE(half.sessions[1].first,QTime(13,0));QCOMPARE(half.sessions[1].second,QTime(13,30));
        auto tiny=c.limitedDailyHours(0.001);
        QCOMPARE(tiny.sessions.size(),1);
        QCOMPARE(tiny.sessions[0].second,QTime(8,0,3));
        // A 1-minute task at 3 seconds per day finishes after 20 working days, without hanging.
        Resource crew;crew.id=1;crew.type=ResourceType::Crew;crew.skills={"杂工"};
        Activity a;a.id=1;a.durationMinutes=1;a.crewRequired=true;a.trade="杂工";
        ScheduleOptions options;options.crewMaxDailyHours=0.001;
        auto result=SchedulingEngine::calculate(ScheduleModel{{a},{},civil(QDate(2026,11,2),QTime(8,0)),{},QVector<Resource>{crew}},options);
        QVERIFY(result.isComplete());
        QCOMPARE(result.dates[1].start,civil(QDate(2026,11,2),QTime(8,0)));
        QCOMPARE(result.dates[1].finish,civil(QDate(2026,11,27),QTime(8,0,3)));
        QVERIFY2(result.violations.isEmpty(),qPrintable(result.violations.value(1).join(";")));
    }
    void dateBoundsAndCancellation(){
        WorkCalendar c;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,c.nextWorkingDay(QDate()));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,c.previousWorkingDay(QDate()));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,c.workingDaysBetween(QDate(),QDate(2026,1,1)));
        const QDate maxDate(INT_MAX,12,31),minDate(INT_MIN,1,1);
        QVERIFY(maxDate.isValid() && minDate.isValid());
        c.exceptions[maxDate]=false;
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,c.nextWorkingDay(maxDate));
        c.exceptions[minDate]=false;
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,c.previousWorkingDay(minDate));
        QCOMPARE(c.workingDaysBetween(QDate(2026,9,7),QDate(2026,9,18)),10);
        QCOMPARE(c.finishFromStart(QDate(2026,9,4),2),qMakePair(QDate(2026,9,4),QDate(2026,9,7)));
        // Long iteration polls cancellation checkpoints.
        int polls=0;
        c.checkpoint=[&](QDate){++polls;if(polls>=3)throw std::runtime_error("cancelled");};
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,c.workingDaysBetween(QDate(2026,1,1),QDate(2026,12,31)));
        QVERIFY(polls>=3);
        polls=0;c.checkpoint={};
        c.exceptions[QDate(2026,9,4)]=false;c.exceptions[QDate(2026,9,7)]=false;
        c.exceptions[QDate(2026,9,5)]=false;c.exceptions[QDate(2026,9,6)]=false;
        int seen=0;c.checkpoint=[&](QDate){++seen;};
        QCOMPARE(c.nextWorkingDay(QDate(2026,9,4)),QDate(2026,9,8));
        QVERIFY(seen>=4);
        seen=0;
        QCOMPARE(c.previousWorkingDay(QDate(2026,9,7)),QDate(2026,9,3));
        QVERIFY(seen>=4);
    }
    void zeroWorkdayLagIsIdentity(){
        WorkCalendar calendar;
        Dependency relation{1,2,0,LagCalendar::Workday};
        const auto noon=civil(QDate(2026,12,28),QTime(12,0));
        QCOMPARE(constraint::applyLag(relation,noon,calendar),noon);
        // A tiny lag that rounds to zero milliseconds is also the identity.
        relation.lagDays=1e-12;
        QCOMPARE(constraint::applyLag(relation,noon,calendar),noon);
        // Positive whole-day lags still count working minutes and skip weekends.
        relation.lagDays=1;
        const auto friday=civil(QDate(2026,12,25),QTime(17,0));
        QCOMPARE(constraint::applyLag(relation,friday,calendar),civil(QDate(2026,12,28),QTime(17,0)));
        relation.calendar=LagCalendar::CalendarDay;
        QCOMPARE(constraint::applyLag(relation,friday,calendar),civil(QDate(2026,12,26),QTime(17,0)));
        relation.lagDays=0;
        QCOMPARE(constraint::applyLag(relation,noon,calendar),noon);
    }
};

QTEST_GUILESS_MAIN(CalendarTests)
#include "calendar_tests.moc"
