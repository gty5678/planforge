#include <QtTest>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include "planforge/scheduler.h"
using namespace pf;
namespace {
QDateTime timeValue(const QJsonValue &value,QTime defaultTime=QTime(8,0)) {
    const auto text=value.toString(); if (text.isEmpty()) return {};
    if (text.size()==10) return civil(QDate::fromString(text,Qt::ISODate),defaultTime);
    auto valueTime=QDateTime::fromString(text,Qt::ISODate); return civil(valueTime.date(),valueTime.time());
}
std::optional<int> optionalId(const QJsonValue &value) {return value.isNull() || value.isUndefined()?std::nullopt:std::optional<int>(value.toInt());}
Resource resource(const QJsonObject &o) {
    Resource r; r.id=o["id"].toInt(); r.name=o["name"].toString();
    r.type=resourceType(o["resource_type"].toString("resource"));r.capacity=o["capacity"].toDouble(1);r.demand=o["demand_amount"].toDouble(1);r.enabled=o["enabled"].toVariant().isNull()?true:o["enabled"].toVariant().toBool();
    for (const auto &skill:o["skills"].toArray()) r.skills.append(skill.toString());
    auto exceptions=o["availability_exceptions"].toObject();
    for (auto it=exceptions.begin();it!=exceptions.end();++it) r.availabilityExceptions[QDate::fromString(it.key(),Qt::ISODate)]=it.value().toVariant().toBool();
    r.activationEventId=optionalId(o["activation_event_id"]);r.deactivationEventId=optionalId(o["deactivation_event_id"]);r.pathSegmentId=optionalId(o["path_segment_id"]);
    r.availableFrom=QDate::fromString(o["available_from"].toString(),Qt::ISODate);r.availableUntil=QDate::fromString(o["available_until"].toString(),Qt::ISODate);
    return r;
}
Activity activity(const QJsonObject &o,QTime dayStart) {
    Activity a; a.id=o["id"].toInt();a.name=o["name"].toString();
    a.durationMinutes=o["duration_minutes"].isNull() || !o.contains("duration_minutes")?int(std::nearbyint(o["duration"].toDouble()*480)):o["duration_minutes"].toInt();
    a.parentId=optionalId(o["parent_id"]);a.type=activityType(o["task_type"].toString("work"));a.calendar=calendarType(o["calendar_type"].toString("working"));
    a.eventStatus=eventStatus(o["event_status"].toString("derived"));a.eventTime=timeValue(o["event_time"]);a.earliestStart=timeValue(o["constraint_start"],dayStart);
    a.noisy=o["has_noise"].toVariant().toBool();a.trade=o["trade"].toString(QStringLiteral("杂工"));a.crewRequired=o["crew_required"].toBool();
    a.priority=o["priority"].toInt(50);a.sortOrder=o["sort_order"].toInt();a.spatialOccupancy=spatialOccupancy(o["spatial_occupancy_mode"].toString("reduce"));a.trafficReduction=o["traffic_reduction"].toDouble(1);
    for (const auto &r:o["resources"].toArray()) a.resources.append(resource(r.toObject()));
    auto start=timeValue(o["calculated_start"]),finish=timeValue(o["calculated_finish"]);
    if (start.isValid() && finish.isValid()) a.previousDates=Span{start,finish};
    a.previousCrewId=optionalId(o["calculated_crew_id"]);
    if (o["assigned_crew"].isObject()) a.assignedCrew=resource(o["assigned_crew"].toObject());
    return a;
}
}
class SchedulerParityTests:public QObject {
    Q_OBJECT
private slots:
    void estimateCalendar(){
        Activity a;a.id=1;a.crewRequired=false;a.calendar=CalendarType::Elapsed;
        a.production.mode=DurationMode::Estimate;a.production.quantity=200;a.production.unit="m²";a.production.unitsPerCrewHour=5;
        ScheduleModel m{{a},{},civil(QDate(2026,12,7),QTime(8,0))};
        QCOMPARE(SchedulingEngine::calculate(m,{}).dates[1].finish,civil(QDate(2026,12,11),QTime(17,0)));
    }
    void reference_data() {
        QTest::addColumn<QJsonObject>("scenario");
        int index=0;
        const auto auditFile=qEnvironmentVariable("PLANFORGE_PARITY_FIXTURE");
        const auto paths=auditFile.isEmpty()?QStringList{QStringLiteral(SCHEDULER_FIXTURE),QFileInfo(QStringLiteral(SCHEDULER_FIXTURE)).dir().filePath("line_review_scheduler.json")}:QStringList{auditFile};
        for(const auto &path:paths){
            QFile file(path);QVERIFY2(file.open(QIODevice::ReadOnly),qPrintable(path));QJsonParseError error;auto document=QJsonDocument::fromJson(file.readAll(),&error);QCOMPARE(error.error,QJsonParseError::NoError);QVERIFY(document.isArray());
            for (const auto &row:document.array()) {auto o=row.toObject();QTest::newRow((QString::number(++index)+"_"+o["name"].toString()).toUtf8().constData())<<o;}
        }
    }
    void reference() {
        QFETCH(QJsonObject,scenario);
        const auto referenceDependencies=scenario["dependencies"].toArray();
        for (const auto &row:referenceDependencies)
            if (row.toObject()["relation_type"].toString("FS")!="FS")
                QSKIP("Reference case uses relation types retired by the FS-only model.");
        try {
            WorkCalendar calendar;
            if (scenario["calendar"].isObject()) {
                auto c=scenario["calendar"].toObject();calendar.weekendWorking=c["weekend_working"].toBool();calendar.ignoreNoiseRestrictions=c["ignore_noise_restrictions"].toBool();
                auto exceptions=c["exceptions"].toObject();for (auto it=exceptions.begin();it!=exceptions.end();++it) calendar.exceptions[QDate::fromString(it.key(),Qt::ISODate)]=it.value().toBool();
                calendar.sessions.clear();for (const auto &pair:c["sessions"].toArray()) {auto p=pair.toArray();calendar.sessions.append({QTime::fromString(p[0].toString(),Qt::ISODate),QTime::fromString(p[1].toString(),Qt::ISODate)});}
            }
            QVector<Activity> tasks;for (const auto &row:scenario["tasks"].toArray()) tasks.append(activity(row.toObject(),calendar.sessions.first().first));
            QVector<Dependency> dependencies;for(const auto &row:referenceDependencies) {auto d=row.toObject();dependencies.append({d["predecessor_id"].toInt(),d["successor_id"].toInt(),d["lag_days"].toDouble(),lagCalendar(d["lag_unit"].toString("calendar_day")),d["constraint_category"].toString("process")});}
            std::optional<QVector<Resource>> resources;
            if (scenario["available_resources"].isArray()) {resources=QVector<Resource>{};for(const auto &row:scenario["available_resources"].toArray()) resources->append(resource(row.toObject()));}
            ScheduleOptions options;auto o=scenario["options"].toObject();
            auto goal=o["optimization_goal"].toString("stable");
            if(goal=="earliest") options.optimizationGoal=OptimizationGoal::Earliest;else if(goal=="continuity") options.optimizationGoal=OptimizationGoal::Continuity;else if(goal!="stable") throw std::invalid_argument("未知优化目标");
            auto mode=o["resource_leveling_mode"].toString("delay");if(mode=="allow_overload") options.resourceLevelingMode=ResourceLevelingMode::AllowOverload;else if(mode!="delay") throw std::invalid_argument("未知资源平衡方式");
            options.statusDate=QDate::fromString(o["status_date"].toString(),Qt::ISODate);if(o["crew_max_daily_hours"].isDouble()) options.crewMaxDailyHours=o["crew_max_daily_hours"].toDouble();options.crewMaxConsecutiveDays=o["crew_max_consecutive_days"].toInt();
            if (scenario["kind"].toString()=="crew") {
                ScheduleResult schedule;
                for (const auto &task:tasks) if (task.previousDates) schedule.dates[task.id]=*task.previousDates;
                auto intervals=crewActualWorkIntervals(tasks,schedule,resource(scenario["crew"].toObject()),calendar,scenario["max_consecutive_days"].toInt());
                QJsonArray actual;
                for (const auto &r:intervals)actual.append(QJsonObject{{"task_id",r.taskId},{"task_name",r.taskName},{"task_type",token(r.taskType)},{"location",r.location},
                    {"start",r.dates.start.toString("yyyy-MM-dd'T'HH:mm:ss")},{"finish",r.dates.finish.toString("yyyy-MM-dd'T'HH:mm:ss")},{"hours",r.hours}});
                QCOMPARE(actual,scenario["expected"].toArray());return;
            }
            if (scenario["kind"].toString()=="critical") {
                ScheduleResult schedule;
                for (const auto &task:tasks) if (task.previousDates) schedule.dates[task.id]=*task.previousDates;
                std::optional<double> daily;
                if (scenario["crew_max_daily_hours"].isDouble()) daily=scenario["crew_max_daily_hours"].toDouble();
                auto result=criticalPath(tasks,dependencies,schedule,calendar,daily);
                QJsonArray ids,process,driving;
                auto sorted=result.taskIds.values();std::sort(sorted.begin(),sorted.end());for(int id:sorted)ids.append(id);
                for(const auto &[a,b]:result.processLinks)process.append(QJsonArray{a,b,"FS"});
                for(const auto &[a,b,kind]:result.drivingLinks)driving.append(QJsonArray{a,b,kind});
                auto expected=scenario["expected"].toObject();
                QVERIFY2(!scenario.contains("error"),"参考实现拒绝的关键路径输入被接受");
                QCOMPARE(ids,expected["task_ids"].toArray());QCOMPARE(process,expected["process_links"].toArray());QCOMPARE(driving,expected["driving_links"].toArray());return;
            }
            auto result=SchedulingEngine::calculate(tasks,dependencies,timeValue(scenario["project_start"],calendar.sessions.first().first),calendar,resources,options);
            QVERIFY2(!scenario.contains("error"),"参考实现拒绝的输入被 C++ 接受");
            QJsonObject dates,assignments,reasons;
            for(auto it=result.dates.cbegin();it!=result.dates.cend();++it) dates[QString::number(it.key())]=QJsonArray{it->start.toString("yyyy-MM-dd'T'HH:mm"),it->finish.toString("yyyy-MM-dd'T'HH:mm")};
            for(auto it=result.crewAssignments.cbegin();it!=result.crewAssignments.cend();++it) assignments[QString::number(it.key())]=it.value();
            for(auto it=result.reasons.cbegin();it!=result.reasons.cend();++it) reasons[QString::number(it.key())]=it.value();
            auto expected=scenario["expected"].toObject();
            QCOMPARE(dates,expected["dates"].toObject());QCOMPARE(assignments,expected["crew_assignments"].toObject());QCOMPARE(reasons,expected["reasons"].toObject());
        } catch (const std::exception &error) {QVERIFY2(scenario.contains("error"),error.what());}
    }
};
QTEST_GUILESS_MAIN(SchedulerParityTests)
#include "scheduler_parity_tests.moc"
