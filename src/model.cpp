#include "planforge/model.h"
#include "planforge/templates.h"
#include "planforge/paths.h"
#include <stdexcept>
#include <cmath>
#include <limits>
#include <array>
namespace {
template<class T, std::size_t N> QString encode(T value, const std::array<std::pair<T, const char *>, N> &entries) {
    for (const auto &[key, text]:entries) if (key==value) return QString::fromLatin1(text);
    throw std::invalid_argument("未知领域枚举值");
}
template<class T, std::size_t N> T decode(const QString &value, const std::array<std::pair<T, const char *>, N> &entries) {
    for (const auto &[key,text]:entries) if (value==QLatin1String(text)) return key;
    throw std::invalid_argument(("未知领域值: "+value).toStdString());
}
}
namespace pf {
namespace {
constexpr std::array<std::pair<PathNodeType, const char *>, 6> kPathNodeTokens{{
    {PathNodeType::Junction,"junction"},{PathNodeType::Entrance,"entrance"},{PathNodeType::Loading,"loading"},
    {PathNodeType::Elevator,"elevator"},{PathNodeType::Stair,"stair"},{PathNodeType::Workface,"workface"}}};
constexpr std::array<std::pair<PathDirection, const char *>, 2> kPathDirectionTokens{{
    {PathDirection::TwoWay,"two_way"},{PathDirection::Forward,"forward"}}};
constexpr std::array<std::pair<StepRole, const char *>, 4> kStepRoleTokens{{
    {StepRole::Prerequisite,"prerequisite"},{StepRole::Execution,"execution"},
    {StepRole::Postcondition,"postcondition"},{StepRole::Output,"output"}}};
constexpr std::array<std::pair<OptimizationGoal, const char *>, 3> kOptimizationGoalTokens{{
    {OptimizationGoal::Stable,"stable"},{OptimizationGoal::Earliest,"earliest"},{OptimizationGoal::Continuity,"continuity"}}};
constexpr std::array<std::pair<ResourceLevelingMode, const char *>, 2> kResourceLevelingModeTokens{{
    {ResourceLevelingMode::Delay,"delay"},{ResourceLevelingMode::AllowOverload,"allow_overload"}}};
constexpr std::array<std::pair<ResourceType, const char *>, 6> kResourceTypeTokens{{
    {ResourceType::Resource,"resource"},{ResourceType::Crew,"crew"},{ResourceType::Workface,"workface"},
    {ResourceType::Access,"access"},{ResourceType::Equipment,"equipment"},{ResourceType::Inspector,"inspector"}}};
constexpr std::array<std::pair<CalendarType, const char *>, 2> kCalendarTypeTokens{{
    {CalendarType::Working,"working"},{CalendarType::Elapsed,"elapsed"}}};
constexpr std::array<std::pair<ActivityType, const char *>, 5> kActivityTypeTokens{{
    {ActivityType::Construction,"work"},{ActivityType::Logistics,"logistics"},{ActivityType::Waiting,"wait"},
    {ActivityType::Inspection,"inspection"},{ActivityType::Milestone,"milestone"}}};
constexpr std::array<std::pair<EventStatus, const char *>, 4> kEventStatusTokens{{
    {EventStatus::Derived,"derived"},{EventStatus::Pending,"pending"},{EventStatus::Planned,"planned"},{EventStatus::Occurred,"occurred"}}};
constexpr std::array<std::pair<LagCalendar, const char *>, 2> kLagCalendarTokens{{
    {LagCalendar::Workday,"workday"},{LagCalendar::CalendarDay,"calendar_day"}}};
constexpr std::array<std::pair<SpatialOccupancy, const char *>, 3> kSpatialOccupancyTokens{{
    {SpatialOccupancy::Normal,"normal"},{SpatialOccupancy::Reduce,"reduce"},{SpatialOccupancy::Close,"close"}}};
}
std::optional<int> forecastMinutes(const Activity &task){
    const auto &model=task.production;const auto &facts=task.execution;
    if(model.mode<DurationMode::Fixed || model.mode>DurationMode::Estimate)throw std::invalid_argument("工期模式无效");
    if(!usesProduction(model.mode)){
        if(facts.actualStart.isValid())return facts.remainingDurationMinutes;
        return task.durationMinutes;
    }
    if(!std::isfinite(model.quantity) || model.quantity<=0 || model.unit.trimmed().isEmpty() ||
       !std::isfinite(model.unitsPerCrewHour) || model.unitsPerCrewHour<=0 || !std::isfinite(model.efficiency) || model.efficiency<=0 || model.efficiency>1)
        throw std::invalid_argument("请填写正工程量、单位、正小时产量及 (0,1] 效率");
    if(facts.completedQuantity.value_or(0)>model.quantity)throw std::invalid_argument("已完量超过工程量，请核对单位和总量");
    if(facts.remainingDurationMinutes)return facts.remainingDurationMinutes;
    if(facts.actualStart.isValid() && !facts.completedQuantity)return std::nullopt;
    const double remaining=model.quantity-facts.completedQuantity.value_or(0);
    if(remaining==0)return std::nullopt;
    double raw=remaining/model.unitsPerCrewHour/model.efficiency*60;
    // Decimal input can land a few ULPs above an integral minute.
    const double nearest=std::round(raw);
    if(nearest>=1 && std::abs(raw-nearest)<=4*std::numeric_limits<double>::epsilon()*raw)raw=nearest;
    const double minutes=std::ceil(raw);
    if(!std::isfinite(minutes) || minutes<1 || minutes>std::numeric_limits<int>::max())throw std::invalid_argument("预计工期超出分钟范围");
    return int(minutes);
}
namespace {
void validateWorkIntervals(const QVector<Span> &intervals,QDateTime actualStart,QDateTime actualFinish,QDateTime boundary){
    if(!actualStart.isValid() && !intervals.isEmpty())throw std::invalid_argument("未开工不能填报施工记录");
    auto cursor=actualStart;
    for(const auto &part:intervals){
        if(!part.start.isValid() || part.start<cursor || part.finish<=part.start || (boundary.isValid() && part.finish>boundary) || (actualFinish.isValid() && part.finish>actualFinish))
            throw std::invalid_argument("实际工作区间须有序、不重叠且在实绩范围内");
        cursor=part.finish;
    }
}
}
void ActivityExecution::validate(QDateTime boundary) const {
    using enum ExecutionStatus;
    if(status<Unknown || status>Cancelled)throw std::invalid_argument("未知施工状态");
    const bool active=status==InProgress || status==Suspended;
    if((active || status==Completed) && !actualStart.isValid())throw std::invalid_argument("请填写实际开工时间");
    if((status==Unknown || status==NotStarted) && actualStart.isValid())throw std::invalid_argument("未确认开工不能填写实际开工时间");
    if((status==Completed)!=actualFinish.isValid() || (actualFinish.isValid() && actualFinish<actualStart))
        throw std::invalid_argument("仅完工任务必须填写不早于开工的实际完工时间");
    if(boundary.isValid() && (actualStart>boundary || actualFinish>boundary))throw std::invalid_argument("实绩晚于基准时刻");
    if(resumeAt.isValid() && (status!=Suspended || resumeAt<actualStart))throw std::invalid_argument("预计复工时间无效");
    if(remainingDurationMinutes && (!active || *remainingDurationMinutes<=0))throw std::invalid_argument("仅在施或暂停可填正数剩余分钟");
    if(!actualStart.isValid() && (completedQuantity || actualCrewId || !actualWorkIntervals.isEmpty()))throw std::invalid_argument("未开工不能填报施工记录");
    if(completedQuantity && (!std::isfinite(*completedQuantity) || *completedQuantity<0))throw std::invalid_argument("已完工程量无效");
    for(auto [id,amount]:actualDemand.asKeyValueRange())
        if(!actualOccupancy.contains(id) || actualOccupancy[id].isEmpty() || !std::isfinite(amount) || amount<=0)
            throw std::invalid_argument("实际占用量无效");
    for(auto it=actualOccupancy.cbegin();it!=actualOccupancy.cend();++it){
        if(it.key()<=0 || it.key()==actualCrewId)throw std::invalid_argument("实际占用资源无效或重复");
        validateWorkIntervals(it.value(),actualStart,actualFinish,boundary);
    }
    validateWorkIntervals(actualWorkIntervals,actualStart,actualFinish,boundary);
}
QString Activity::displayName(bool summary, const QMap<int,Resource> &pool) const {
    if(summary)return name;
    QStringList workfaces;
    auto add=[&](const Resource &resource){
        if(resource.servesAsWorkface() && !resource.name.isEmpty() && !workfaces.contains(resource.name))
            workfaces.append(resource.name);
    };
    for(const auto &resource:resources)add(resource);
    for(const auto &requirement:requirements){
        auto it=pool.constFind(requirement.resourceId);
        if(it!=pool.cend())add(it.value());
    }
    return workfaces.isEmpty()?name:name+QStringLiteral(" · ")+workfaces.join(QStringLiteral("、"));
}

QString token(PathNodeType v) {return encode(v,kPathNodeTokens);}
PathNodeType pathNodeType(const QString &v) {return decode(v,kPathNodeTokens);}
QString token(PathDirection v) {return encode(v,kPathDirectionTokens);}
PathDirection pathDirection(const QString &v) {return decode(v,kPathDirectionTokens);}
QString token(StepRole v) {return encode(v,kStepRoleTokens);}
StepRole stepRole(const QString &v) {return decode(v,kStepRoleTokens);}
QString token(OptimizationGoal v) {return encode(v,kOptimizationGoalTokens);}
QString token(ResourceLevelingMode v) {return encode(v,kResourceLevelingModeTokens);}
OptimizationGoal optimizationGoal(const QString &v) {return decode(v,kOptimizationGoalTokens);}
ResourceLevelingMode resourceLevelingMode(const QString &v) {return decode(v,kResourceLevelingModeTokens);}
QString token(ResourceType v) {return encode(v,kResourceTypeTokens);}
ResourceType resourceType(const QString &v) {return decode(v,kResourceTypeTokens);}
QString token(CalendarType v) {return encode(v,kCalendarTypeTokens);}
QString token(ActivityType v) {return encode(v,kActivityTypeTokens);}
QString token(EventStatus v) {return encode(v,kEventStatusTokens);}
QString token(LagCalendar v) {return encode(v,kLagCalendarTokens);}
QString token(SpatialOccupancy v) {return encode(v,kSpatialOccupancyTokens);}
CalendarType calendarType(const QString &v) {return decode(v,kCalendarTypeTokens);}
ActivityType activityType(const QString &v) {return decode(v,kActivityTypeTokens);}
EventStatus eventStatus(const QString &v) {return decode(v,kEventStatusTokens);}
LagCalendar lagCalendar(const QString &v) {return decode(v,kLagCalendarTokens);}
SpatialOccupancy spatialOccupancy(const QString &v) {return decode(v,kSpatialOccupancyTokens);}
}
