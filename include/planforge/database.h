#pragma once
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariantMap>
#include <functional>
#include "model.h"
#include "project_settings.h"
#include "templates.h"
#include "paths.h"

namespace pf {
using Rows = QVector<QVariantMap>;
// One short-lived connection per transaction: rollback on every exception.
class DatabaseSession {
public:
    explicit DatabaseSession(const QString &path);
    ~DatabaseSession();
    DatabaseSession(const DatabaseSession &) = delete;
    DatabaseSession &operator=(const DatabaseSession &) = delete;
    QSqlQuery execute(const QString &sql, const QVariantList &parameters = {});
    Rows rows(const QString &sql, const QVariantList &parameters = {});
    void commit();
private:
    QString name_;
    QSqlDatabase connection_;
    bool committed_ = false;
};
struct StoredScheduleResult {
    std::optional<Span> dates;
    std::optional<int> crewId;
    std::optional<double> totalFloat;
    std::optional<double> freeFloat;
    QString reason;
    std::optional<QVector<Span>> productiveIntervals;
    QMap<int,QVector<Span>> occupancy{};
    std::optional<ExecutionStatus> executionStatus{};
    std::optional<int> forecastMinutes{};
};
enum class SuccessorDependencyStatus { New, Existing, Conflict, Cycle, InvalidTask };
struct WorkfaceSplit {int workfaceId;int durationMinutes;};
struct WorkfaceFlowMatch {
    int workfaceId;
    QString name;
    std::optional<int> predecessor;
    std::optional<int> successor;
    std::optional<SuccessorDependencyStatus> status;
};
struct ConstraintRow {QString kind;QString category;QString subject;QString rule;QString status;};
class Database {
public:
    explicit Database(QString path);
    const QString &path() const { return path_; }
    void session(const std::function<void(DatabaseSession &)> &operation) const;
    QVariantMap settings() const;
    ProjectSettings projectSettings() const;
    void updateSettings(const ProjectSettings &settings);
    QMap<QString,int> viewExpansionDepths() const;
    void setViewExpansionDepth(const QString &view, int visibleLevels);
    QVector<CalendarException> calendarExceptions() const;
    QMap<QDate,bool> calendarExceptionMap() const;
    void saveCalendarException(QDate date,bool working,const QString &name = {});
    void deleteCalendarException(QDate date);
    QVector<TradeDefinition> trades() const;
    void addTrade(QString name,QString color);
    void updateTrade(const QString &oldName,QString name,QString color);
    void deleteTrade(const QString &name);
    QVector<ProcessTemplate> processTemplates() const;
    int addProcessTemplate(ProcessTemplate process);
    int copyProcessTemplateFrom(const Database &source,int templateId);
    void updateProcessTemplate(int id,ProcessTemplate process);
    void deleteProcessTemplate(int id);
    QVector<Dependency> processTemplateDependencies() const;
    int addProcessTemplateDependency(const Dependency &dependency);
    void deleteProcessTemplateDependency(int id);
    QVector<WorkTemplateStep> workTemplateSteps(int templateId) const;
    int addWorkTemplateStep(WorkTemplateStep step);
    void updateWorkTemplateStep(int id,WorkTemplateStep step);
    void deleteWorkTemplateStep(int id);
    QVector<Dependency> workTemplateStepDependencies(int templateId) const;
    int addWorkTemplateStepDependency(int templateId,const Dependency &dependency);
    void deleteWorkTemplateStepDependency(int id);
    int createWorkTemplateInstance(int templateId,QString name,std::optional<int> parentId = std::nullopt,QDateTime constraintStart = {});
    int syncWorkTemplateDependencies();
    int syncProcessTemplateDependencies();
    QVector<PathNode> pathNodes() const;
    int addPathNode(PathNode node);
    void updatePathNode(int id,PathNode node);
    void deletePathNode(int id);
    QVector<PathSegment> pathSegments() const;
    int addPathSegment(PathSegment segment);
    void updatePathSegment(int id,PathSegment segment);
    void deletePathSegment(int id);
    QVector<CalendarException> pathSegmentCalendarExceptions(int id) const;
    void savePathSegmentCalendarException(int id,QDate date,bool available,const QString &name = {});
    void deletePathSegmentCalendarException(int id,QDate date);
    QVector<RouteTemplate> routeTemplates() const;
    int addRouteTemplate(RouteTemplate route);
    void updateRouteTemplate(int id,RouteTemplate route);
    void deleteRouteTemplate(int id);
    QVector<RouteStep> routeTemplateSteps(int id) const;
    int addRouteTemplateStep(RouteStep step);
    void deleteRouteTemplateStep(int id);
    RouteInstance createRouteInstance(int routeId,QString name,std::optional<int> parentId = std::nullopt,QDateTime constraintStart = {});
    QVector<Activity> tasks(std::optional<int> scheduleRunId = std::nullopt) const;
    Rows taskRows() const;
    std::optional<Activity> task(int id) const;
    void saveExecution(int id,const ActivityExecution &execution);
    SiteConditions siteConditions() const;
    static void writeSite(DatabaseSession &session,const SiteConditions &site);
    void saveSiteConditions(const SiteConditions &site);
    QString currentTimeline() const;
    void saveProduction(int id,const ProductionModel &production,bool updateStandard=false);
    std::optional<ProductionModel> productionStandard(int templateId) const;
    void saveOccupancy(int id,OccupancyMode crew,const QVector<Resource> &demands);
    QVector<Activity> leafTasks() const;
    QVector<Activity> directChildren(int parentId) const;
    QVector<Activity> flowSummaries() const;
    QVector<ConstraintRow> constraintOverview() const;
    int addTask(Activity task, const QVector<int> &resourceIds = {});
    enum class DurationEdit { Existing, KeepSummary, SplitTotal };
    bool isWorkfaceSplitSummary(int summaryId) const;
    void updateTask(int id, Activity task, std::optional<QVector<int>> resourceIds = std::nullopt,
                    bool applyTradeToChildren = false, DurationEdit durationEdit = DurationEdit::Existing);
    void deleteTask(int id);
    void moveTask(int id, std::optional<int> parentId, std::optional<int> beforeId = std::nullopt,
                  const QVector<int> &displayedSiblings = {});
    QVector<int> descendantIds(int id) const;
    QVector<int> splitTaskByWorkfaces(int id, const QVector<WorkfaceSplit> &splits);
    QVector<WorkfaceFlowMatch> previewWorkfaceFlow(int predecessorSummaryId, int successorSummaryId,
                                                 std::optional<int> minimumLag = std::nullopt) const;
    QVector<int> createFlowRelations(int predecessorSummaryId, int successorSummaryId, int minimumLag);
    QVector<Dependency> dependencies() const;
    int addDependency(const Dependency &dependency);
    QMap<int, SuccessorDependencyStatus> previewSuccessorDependencies(const Dependency &rule, const QVector<int> &successors) const;
    int addSuccessorDependencies(const Dependency &rule, const QVector<int> &successors);
    QMap<int, SuccessorDependencyStatus> previewPredecessorDependencies(const Dependency &rule, const QVector<int> &predecessors) const;
    int addPredecessorDependencies(const Dependency &rule, const QVector<int> &predecessors);
    int addWorkfaceSequence(const Dependency &rule, int summaryId, const QVector<int> &orderedTasks);
    void updateDependency(int id, const Dependency &dependency);
    void deleteDependencies(const QVector<int> &ids);
    QVector<int> flowDependencyIds(int id) const;
    QVector<Resource> resources(std::optional<ResourceType> type = std::nullopt) const;
    QVector<Resource> spatialObjects() const;
    QVector<Resource> operationalResources() const;
    int addResource(Resource resource);
    void updateResource(int id,Resource resource,bool replaceSkills = true);
    void deleteResource(int id);
    QVector<MaterialDelivery> materialDeliveries() const;
    int saveMaterialDelivery(MaterialDelivery delivery);
    void deleteMaterialDelivery(int id);
    void saveCrewCalendarExceptions(int crewId,const QVector<QDate> &dates,bool working,const QString &name = {},
        std::optional<int> capacity = std::nullopt);
    QVector<CalendarException> crewCalendarExceptions(int crewId) const;
    void deleteCrewCalendarExceptions(int crewId,const QVector<QDate> &dates);
    QMap<int,StoredScheduleResult> scheduleResults(std::optional<int> runId = std::nullopt) const;
    ScheduleResult loadSchedule(std::optional<int> runId=std::nullopt) const;
    QByteArray inputDigest(const ProjectSettings &) const;
    Rows scheduleRuns() const;
    std::optional<int> currentScheduleRunId() const;
    void setCurrentScheduleRun(int id);
    int saveSchedule(const QMap<int, StoredScheduleResult> &results,
        QString name = {}, QString statusDate = {}, QString optimizationGoal = {},const ScheduleResult *audit=nullptr);
private:
    void initialize();
    QString path_;
};
}
