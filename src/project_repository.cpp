#include "planforge/database.h"
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
using namespace pf;
QVariant dateValue(QDate date){return date.isValid()?QVariant(date.toString(Qt::ISODate)):QVariant(QMetaType::fromType<QString>());}
void validateTrade(QString &name,QString &color) {
    name=name.trimmed();color=color.toUpper();
    if(name.isEmpty())throw std::invalid_argument("工种名称不能为空");
    if(!QRegularExpression("^#[0-9A-F]{6}$").match(color).hasMatch())throw std::invalid_argument("工种颜色无效");
}
// Identifiers are a closed, compiled list; user values are always parameters.
const QVector<QPair<QString,QString>> tradeReferences{{"tasks","trade"},{"process_templates","default_trade"},{"work_template_steps","default_trade"},{"crew_skills","trade"},{"route_templates","default_trade"}};
}
namespace pf {
ProjectSettings Database::projectSettings() const {
    auto row=settings();ProjectSettings p;
    p.planName=row["plan_name"].toString();p.projectStart=QDate::fromString(row["project_start"].toString(),Qt::ISODate);
    p.weekendWorking=row["weekend_working"].toBool();p.ignoreNoiseRestrictions=row["ignore_noise_restrictions"].toBool();p.workSessions=row["work_sessions"].toString();
    p.requiredFinish=QDate::fromString(row["required_finish"].toString(),Qt::ISODate);p.statusDate=QDate::fromString(row["status_date"].toString(),Qt::ISODate);
    p.optimizationGoal=optimizationGoal(row["optimization_goal"].toString());p.overtimeLunch=row["overtime_lunch"].toBool();p.overtimeNight=row["overtime_night"].toBool();p.overtimeHoliday=row["overtime_holiday"].toBool();
    p.crewMaxDailyHours=row["crew_max_daily_hours"].toDouble();p.crewMaxConsecutiveDays=row["crew_max_consecutive_days"].toInt();p.resourceLevelingMode=resourceLevelingMode(row["resource_leveling_mode"].toString());p.autoRecalculate=row["auto_recalculate"].toBool();return p;
}
void Database::updateSettings(const ProjectSettings &p) {
    token(p.optimizationGoal);token(p.resourceLevelingMode);
    if(!p.projectStart.isValid() || !std::isfinite(p.crewMaxDailyHours))throw std::invalid_argument("项目日期或每日工时无效");
    session([&](DatabaseSession &s){s.execute("UPDATE schedule_settings SET plan_name=?,project_start=?,weekend_working=?,ignore_noise_restrictions=?,work_sessions=?,required_finish=?,status_date=?,optimization_goal=?,overtime_lunch=?,overtime_night=?,overtime_holiday=?,crew_max_daily_hours=?,crew_max_consecutive_days=?,resource_leveling_mode=?,auto_recalculate=? WHERE id=1",
        {p.planName,p.projectStart.toString(Qt::ISODate),int(p.weekendWorking),int(p.ignoreNoiseRestrictions),p.workSessions,dateValue(p.requiredFinish),dateValue(p.statusDate),token(p.optimizationGoal),int(p.overtimeLunch),int(p.overtimeNight),int(p.overtimeHoliday),std::max(.01,p.crewMaxDailyHours),std::max(0,p.crewMaxConsecutiveDays),token(p.resourceLevelingMode),int(p.autoRecalculate)});});
}
QVector<CalendarException> Database::calendarExceptions() const {
    QVector<CalendarException> result;
    session([&](DatabaseSession &s){for(const auto &row:s.rows("SELECT * FROM calendar_exceptions ORDER BY exception_date"))result.append({QDate::fromString(row["exception_date"].toString(),Qt::ISODate),row["is_working"].toBool(),row["name"].toString()});});return result;
}
QMap<QDate,bool> Database::calendarExceptionMap() const {QMap<QDate,bool> result;for(const auto &exception:calendarExceptions())result[exception.date]=exception.working;return result;}
void Database::saveCalendarException(QDate date,bool working,const QString &name) {
    if(!date.isValid())throw std::invalid_argument("工作日历日期无效");
    session([&](DatabaseSession &s){s.execute("INSERT INTO calendar_exceptions(exception_date,is_working,name) VALUES(?,?,?) ON CONFLICT(exception_date) DO UPDATE SET is_working=excluded.is_working,name=excluded.name",{date.toString(Qt::ISODate),int(working),name.isNull()?QStringLiteral(""):name});});
}
void Database::deleteCalendarException(QDate date) {session([&](DatabaseSession &s){s.execute("DELETE FROM calendar_exceptions WHERE exception_date=?",{date.toString(Qt::ISODate)});});}
QVector<TradeDefinition> Database::trades() const {
    QVector<TradeDefinition> result;session([&](DatabaseSession &s){for(const auto &row:s.rows("SELECT * FROM trade_definitions ORDER BY sort_order,name"))result.append({row["name"].toString(),row["color"].toString(),row["sort_order"].toInt()});});return result;
}
void Database::addTrade(QString name,QString color) {
    validateTrade(name,color);session([&](DatabaseSession &s){s.execute("INSERT INTO trade_definitions(name,color,sort_order) SELECT ?,?,COALESCE(MAX(sort_order),-1)+1 FROM trade_definitions",{name,color});});
}
void Database::updateTrade(const QString &oldName,QString name,QString color) {
    validateTrade(name,color);if(oldName==QStringLiteral("杂工") && name!=oldName)throw std::invalid_argument("默认杂工不能改名");
    session([&](DatabaseSession &s){
        auto current=s.rows("SELECT sort_order FROM trade_definitions WHERE name=?",{oldName});if(current.isEmpty())throw std::invalid_argument("工种不存在");
        if(name!=oldName) {
            if(!s.rows("SELECT 1 FROM trade_definitions WHERE name=?",{name}).isEmpty())throw std::invalid_argument("已经存在同名工种");
            for(const auto &[table,column]:tradeReferences)s.execute("UPDATE "+table+" SET "+column+"=? WHERE "+column+"=?",{name,oldName});
            s.execute("DELETE FROM trade_definitions WHERE name=?",{oldName});s.execute("INSERT INTO trade_definitions(name,color,sort_order) VALUES(?,?,?)",{name,color,current.first()["sort_order"]});
        } else s.execute("UPDATE trade_definitions SET color=? WHERE name=?",{color,oldName});
    });
}
void Database::deleteTrade(const QString &name) {
    if(name==QStringLiteral("杂工"))throw std::invalid_argument("默认杂工不能删除");
    session([&](DatabaseSession &s){
        for(const auto &[table,column]:tradeReferences)if(!s.rows("SELECT 1 FROM "+table+" WHERE "+column+"=? LIMIT 1",{name}).isEmpty())throw std::invalid_argument("该工种仍被任务、模板或班组使用");
        s.execute("DELETE FROM trade_definitions WHERE name=?",{name});
    });
}
}
