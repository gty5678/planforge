#include "planforge/model.h"
#include "planforge/templates.h"
#include "planforge/paths.h"
#include <QRegularExpression>
#include <stdexcept>
namespace {
template<class T> QString encode(T value, std::initializer_list<std::pair<T, const char *>> entries) {
    for (const auto &[key, text]:entries) if (key==value) return QString::fromLatin1(text);
    throw std::invalid_argument("未知领域枚举值");
}
template<class T> T decode(const QString &value, std::initializer_list<std::pair<T, const char *>> entries) {
    for (const auto &[key,text]:entries) if (value==QLatin1String(text)) return key;
    throw std::invalid_argument(("未知领域值: "+value).toStdString());
}
}
namespace pf {
QString cleanTaskName(QString name) {
    static const QRegularExpression parentheses(QStringLiteral("[（(][^（）()]*[）)]"));
    while (name.contains(parentheses)) name.remove(parentheses);
    return name.trimmed();
}
QString Activity::displayName(bool summary) const {
    QStringList workfaces;
    if (!summary)
        for (const auto &resource:resources)
            if (resource.servesAsWorkface()) workfaces.append(resource.name);
    return workfaces.isEmpty()?name:name+QStringLiteral(" · ")+workfaces.join(QStringLiteral("、"));
}

QString token(PathNodeType v) {return encode<PathNodeType>(v,{{PathNodeType::Junction,"junction"},{PathNodeType::Entrance,"entrance"},{PathNodeType::Loading,"loading"},{PathNodeType::Elevator,"elevator"},{PathNodeType::Stair,"stair"},{PathNodeType::Workface,"workface"}});}
PathNodeType pathNodeType(const QString &v) {return decode<PathNodeType>(v,{{PathNodeType::Junction,"junction"},{PathNodeType::Entrance,"entrance"},{PathNodeType::Loading,"loading"},{PathNodeType::Elevator,"elevator"},{PathNodeType::Stair,"stair"},{PathNodeType::Workface,"workface"}});}
QString token(PathDirection v) {return encode<PathDirection>(v,{{PathDirection::TwoWay,"two_way"},{PathDirection::Forward,"forward"}});}
PathDirection pathDirection(const QString &v) {return decode<PathDirection>(v,{{PathDirection::TwoWay,"two_way"},{PathDirection::Forward,"forward"}});}
QString token(StepRole v) {return encode<StepRole>(v,{{StepRole::Prerequisite,"prerequisite"},{StepRole::Execution,"execution"},{StepRole::Postcondition,"postcondition"},{StepRole::Output,"output"}});}
StepRole stepRole(const QString &v) {return decode<StepRole>(v,{{StepRole::Prerequisite,"prerequisite"},{StepRole::Execution,"execution"},{StepRole::Postcondition,"postcondition"},{StepRole::Output,"output"}});}
QString token(OptimizationGoal v) {return encode<OptimizationGoal>(v,{{OptimizationGoal::Stable,"stable"},{OptimizationGoal::Earliest,"earliest"},{OptimizationGoal::Continuity,"continuity"}});}
QString token(ResourceLevelingMode v) {return encode<ResourceLevelingMode>(v,{{ResourceLevelingMode::Delay,"delay"},{ResourceLevelingMode::AllowOverload,"allow_overload"}});}
OptimizationGoal optimizationGoal(const QString &v) {return decode<OptimizationGoal>(v,{{OptimizationGoal::Stable,"stable"},{OptimizationGoal::Earliest,"earliest"},{OptimizationGoal::Continuity,"continuity"}});}
ResourceLevelingMode resourceLevelingMode(const QString &v) {return decode<ResourceLevelingMode>(v,{{ResourceLevelingMode::Delay,"delay"},{ResourceLevelingMode::AllowOverload,"allow_overload"}});}
QString token(ResourceType v) {return encode<ResourceType>(v,{{ResourceType::Resource,"resource"},{ResourceType::Crew,"crew"},{ResourceType::Workface,"workface"},{ResourceType::Access,"access"},{ResourceType::Equipment,"equipment"},{ResourceType::Inspector,"inspector"}});}
ResourceType resourceType(const QString &v) {return decode<ResourceType>(v,{{ResourceType::Resource,"resource"},{ResourceType::Crew,"crew"},{ResourceType::Workface,"workface"},{ResourceType::Access,"access"},{ResourceType::Equipment,"equipment"},{ResourceType::Inspector,"inspector"}});}
QString token(CalendarType v) {return encode<CalendarType>(v,{{CalendarType::Working,"working"},{CalendarType::Elapsed,"elapsed"}});}
QString token(ActivityType v) {return encode<ActivityType>(v,{{ActivityType::Construction,"work"},{ActivityType::Logistics,"logistics"},{ActivityType::Waiting,"wait"},{ActivityType::Inspection,"inspection"},{ActivityType::Milestone,"milestone"}});}
QString token(EventStatus v) {return encode<EventStatus>(v,{{EventStatus::Derived,"derived"},{EventStatus::Pending,"pending"},{EventStatus::Planned,"planned"},{EventStatus::Occurred,"occurred"}});}
QString token(LagCalendar v) {return encode<LagCalendar>(v,{{LagCalendar::Workday,"workday"},{LagCalendar::CalendarDay,"calendar_day"}});}
QString token(SpatialOccupancy v) {return encode<SpatialOccupancy>(v,{{SpatialOccupancy::Normal,"normal"},{SpatialOccupancy::Reduce,"reduce"},{SpatialOccupancy::Close,"close"}});}
CalendarType calendarType(const QString &v) {return decode<CalendarType>(v,{{CalendarType::Working,"working"},{CalendarType::Elapsed,"elapsed"}});}
ActivityType activityType(const QString &v) {return decode<ActivityType>(v,{{ActivityType::Construction,"work"},{ActivityType::Logistics,"logistics"},{ActivityType::Waiting,"wait"},{ActivityType::Inspection,"inspection"},{ActivityType::Milestone,"milestone"}});}
EventStatus eventStatus(const QString &v) {return decode<EventStatus>(v,{{EventStatus::Derived,"derived"},{EventStatus::Pending,"pending"},{EventStatus::Planned,"planned"},{EventStatus::Occurred,"occurred"}});}
LagCalendar lagCalendar(const QString &v) {return decode<LagCalendar>(v,{{LagCalendar::Workday,"workday"},{LagCalendar::CalendarDay,"calendar_day"}});}
SpatialOccupancy spatialOccupancy(const QString &v) {return decode<SpatialOccupancy>(v,{{SpatialOccupancy::Normal,"normal"},{SpatialOccupancy::Reduce,"reduce"},{SpatialOccupancy::Close,"close"}});}
}
