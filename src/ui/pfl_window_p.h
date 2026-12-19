#pragma once
#include "pfl_window.h"
#include "editing_depth.h"
#include "editing_depth_slider.h"
#include "navigation_target.h"
#include "pfl_display.h"
#include "pfl_source_editor.h"
#include "pfl_charts.h"
#include "pfl_display.h"
#include "pfl_solver_process.h"
#include "task_tree.h"
#include "charts/gantt_widget.h"
#include "charts/network_widget.h"
#include "planforge/text/project_document.h"
#include <tuple>
#include <QCalendarWidget>
#include <QCheckBox>
#include <QCloseEvent>
#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonObject>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QSpinBox>
#include <QToolButton>
#include <QMenu>
#include <QStackedWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QPointer>

namespace pf::ui {
class TaskItem final:public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    static constexpr int PlanColumn=18;
    int chartOrder=0;
    bool operator<(const QTreeWidgetItem &other) const override {
        auto *task=dynamic_cast<const TaskItem *>(&other);
        if(!task)return QTreeWidgetItem::operator<(other);
        auto *tree=treeWidget();
        const int column=tree?tree->sortColumn():-1;
        if(column==PlanColumn)return chartOrder<task->chartOrder;
        if(column==0){
            const auto key=[](const TaskItem *row){
                const auto id=row->data(0,Qt::UserRole);
                return std::tuple(!id.isValid(),row->data(0,Qt::UserRole+1).toInt(),id.toInt(),row->chartOrder,row->text(1));
            };
            return key(this)<key(task);
        }
        const auto a=data(column,Qt::UserRole+1),b=task->data(column,Qt::UserRole+1);
        if(a.isValid() && b.isValid()){
            if(a.typeId()==QMetaType::Double && b.typeId()==QMetaType::Double)return a.toDouble()<b.toDouble();
            if(a.typeId()==QMetaType::LongLong && b.typeId()==QMetaType::LongLong)return a.toLongLong()<b.toLongLong();
            if(a.typeId()==QMetaType::QDateTime && b.typeId()==QMetaType::QDateTime)return a.toDateTime()<b.toDateTime();
            return a.toString().localeAwareCompare(b.toString())<0;
        }
        return text(column).localeAwareCompare(task->text(column))<0;
    }
};

class PflWindow final:public QMainWindow {
    Q_OBJECT
signals:
    void scheduleStarted();
    void scheduleFinished();
    void scheduleFailed(QString diagnostic);
    void solveCancelled(bool stale);
    void projectSaved(QString path);
    void documentTransaction(QString operation);
    void undoCommand();
    void redoCommand();
public:
    static inline const QString ActualsPage=QStringLiteral("actuals");
    enum RecordRole {RecordId=Qt::UserRole,RecordLine,RecordSection,RecordKey};
    static QStringList navigationKey(const text::Record &row);
    struct RuntimeCounters {
        quint64 solveStarts=0, solveCancels=0, solveStaleCancels=0, saves=0, transactions=0,
                undoCommands=0, redoCommands=0, depthApplies=0, depthPreferenceWrites=0;
    };
    RuntimeCounters runtimeCounters() const{return counters;}
    QByteArray documentBytes() const{return doc.bytes();}
    quint64 documentRevision() const{return doc.revision();}
    bool documentDirty() const{return doc.dirty();}
    qsizetype undoDepth() const{return doc.undoDepth();}
    bool canRedo() const{return doc.canRedo();}
    QString lastOperation() const{return doc.lastOperation();}
    QString documentPath() const{return path;}
    QString projectUsageSummaryText() const{return projectUsageSummary;}
    bool hasCurrentResult() const{return current.has_value();}
    bool currentResultValid() const;
    bool editingDepthTemporaryActive() const{return temporaryView.active;}
    QString editingDepthTemporaryTarget() const{return temporaryView.returnPage+"/"+temporaryView.returnSubpage;}
    QString taskConditionSummaryFor(int taskId) const;
    QJsonObject currentResultSignature() const;
    using NavigationTarget=pf::ui::NavigationTarget;
    explicit PflWindow(QString program={},int watchdogMs=-1);
    int checkEngine();
    bool load(const QString &selected,bool create,bool allowRepair=true);
    bool navigateTo(const NavigationTarget &target,QString *reason=nullptr);
    QString solverDescription() const {
        return QString("CLI pid=%1 state=%2").arg(solver.pid()).arg(int(solver.state()));
    }
    QString currentPageId() const {return activePage;}
    QString currentSubpageId() const {return activeSubpage;}
    bool openEntitySelector();
    bool locateTaskInChart(int id,const QString &chartSubpage="gantt");
    // Editing depth: controls only ordinary GUI entry visibility.
    EditingDepth currentEditingDepth() const {return editingDepth.custom?editingDepth.lastPreset:editingDepth.applied;}
    bool editingDepthIsCustom() const {return editingDepth.custom;}
    Features editingDepthFeatures() const {return editingDepth.features();}
    Features editingDepthAppliedFeatures() const {
        const Features base=alwaysFeatures();
        return editingDepth.custom?(editingDepth.customSet|base):presetFeatures(editingDepth.applied);
    }
    void applyEditingDepthPreset(EditingDepth depth);
protected:
    bool eventFilter(QObject *watched,QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
private:
    text::ProjectDocument doc;
    SourceEditor *source=new SourceEditor(doc);
    struct Context {
        quint64 epoch,revision;
        QString path;
        bool operator==(const Context &) const =default;
    };
    quint64 epoch=0;
    Context context() const {return {epoch,doc.revision(),path};}
    enum class Guard {Cancel,Continue,Applied};
    Guard guardDraft(QString advice={});
    bool resolveDraft(bool targeted=false);
    void locateSourceRecord(const text::Record &record);
    void bindProject();
    void setPending(bool needed);
    std::optional<Context> pending;
    bool manualSolve=false,editing=false;
    bool applyDraft();
    void title();
    bool repairFile(const QString &file);
    QString path;
    QFileSystemWatcher watcher;
    QTimer debounce,replan;
    QList<QAction *> projectActions;
    std::function<void()> filterResources,updateTaskActions,updateResourceActions,updateHistory;
    std::function<void()> refreshWorkspaces;
    void setupTaskMenu(QAction *,QAction *,QAction *,QAction *,QAction *,QAction *,QAction *);
    void setupResources(QToolBar *);
    void contextActions(QTreeWidget *,QList<QAction *>);
    QTreeWidget *resourcesView=new QTreeWidget;
    NetworkWidget *single=new NetworkWidget(nullptr,NetworkWidget::Style::SingleNode);
    QAction *validateDraft=nullptr;
    QAction *approveAction=nullptr,*exportAction=nullptr,*saveResult=nullptr;
    QLabel *finishCard=new QLabel("尚未排程");
    QLabel *state=new QLabel("未排程");
    QString displayedPath;
    QSpinBox *depth=new QSpinBox;
    QVector<std::function<void(QString)>> chartPreferences;
    QLabel *tradeLegend=new QLabel;
    QLineEdit *timelineFilter=new QLineEdit;
    QTreeWidget *crewCalendar=new QTreeWidget;
    QTreeWidget *analysis=new QTreeWidget;
    QTreeWidget *timeline=new QTreeWidget;
    QCalendarWidget *crewMonth=new QCalendarWidget;
    QCheckBox *filterCrew=new QCheckBox("只显示所选日期");
    QTreeWidget *records=new QTreeWidget;
    QAction *automatic=nullptr,*cancelAction=nullptr;
    SolverProcess solver;
    quint64 generation=0;
    void request(std::optional<ScheduleResult> existing,QString importPath={});
    ChartPages chartPages;
    std::optional<ScheduleResult> current;
    bool expiredSchedule=false;
    QMap<int,TaskItem *> taskRows;
    TaskTree *rows=new TaskTree;
    GanttWidget *gantt=new GanttWidget;
    NetworkWidget *network=new NetworkWidget;
    QWidget *singleWidget=nullptr;
    QTabWidget *tabs=new QTabWidget;
    QTabWidget *chartTabs=nullptr,*siteTabs=nullptr,*analysisTabs=nullptr,*catalogTabs=nullptr,*spaceTabs=nullptr;
    QWidget *resourcePages=nullptr;
    QTabBar *resourceTabs=nullptr;
    QStackedWidget *resourceStack=nullptr;
    QWidget *resourceListPage=nullptr,*resourceCalendarPage=nullptr,*resourceIntervalsPage=nullptr;
    QWidget *tasksPage=nullptr,*chartsPage=nullptr,*resourcesPage=nullptr,*catalogPage=nullptr,*spacePage=nullptr,*sitePage=nullptr,*analysisPage=nullptr,*sourcePage=nullptr;
    QWidget *chartsGanttPage=nullptr,*chartsDualPage=nullptr,*chartsSinglePage=nullptr;
    QWidget *siteActualsPage=nullptr,*siteMaterialsPage=nullptr,*siteSpatialPage=nullptr,*siteTimelinePage=nullptr;
    QWidget *analysisReportPage=nullptr,*analysisChainPage=nullptr,*analysisBottleneckPage=nullptr,*analysisComparePage=nullptr,*analysisHistoryPage=nullptr;
    QTreeWidget *controlChainTree=nullptr,*bottleneckTree=nullptr;
    QTreeWidget *resourceCalendarSummary=nullptr;
    QTreeWidget *siteActualsView=nullptr,*resourceMaterialsView=nullptr,*siteMaterialsView=nullptr,*siteSpatialView=nullptr;
    QTreeWidget *catalogProcessView=nullptr,*catalogStepView=nullptr,*catalogStepLinkView=nullptr,*catalogLinkView=nullptr,*catalogInstanceView=nullptr;
    QTreeWidget *spaceResourceView=nullptr,*spaceNodeView=nullptr,*spaceSegmentView=nullptr,*spaceRouteView=nullptr,*spaceStateView=nullptr,*spaceConditionView=nullptr,*spaceEffectView=nullptr;
    QDialog *recordsWindow=nullptr;
    QHash<QString,QAction *> recordActions;
    QHash<QString,QWidget *> outerPages,subpages,subpagePages;
    QHash<QWidget *,QPair<QString,QString>> widgetRoutes;
    QString activePage="tasks",activeSubpage="tree";
    QWidget *activeContent=nullptr;
    void addRoute(const QString &page,const QString &subpage,QWidget *content);
    void navigate(const QString &page,const QString &subpage={},bool explicitTarget=false);
    void setActiveState(const QString &page,const QString &subpage);
    bool beginTemporaryView(const QString &page,const QString &subpage,Features required,
                            const QString &focusObject={});
    void endTemporaryView();
    void openWorkfaceCapacityManager();
    void updateTemporaryBar();
    QString rememberedSubpage(const QString &page) const;
    void syncOuterTabVisibility();
    void applyFeatureGating();
    void registerActionGate(QAction *action,Features anyOf,bool hideWhenBlocked=true,bool autoEnable=true);
    void setActionBusiness(QAction *action,std::function<bool()> business);
    void registerDerivedMenu(QMenu *menu);
    bool actionFeatureAllowed(QAction *action) const;
    bool actionBusinessAllowed(QAction *action) const;
    struct ActionGate {Features anyOf=Feature::None;bool hide=true;bool autoEnable=true;std::function<bool()> business;};
    QHash<QAction *,ActionGate> actionGates;
    QList<QMenu *> derivedMenus;
    bool routing=false;
    QHash<QString,QString> pageSubpageMemory;
    QHash<QString,QStringList> pageSubpageHistory;
    struct TemporaryView {
        bool active=false;
        QString returnPage,returnSubpage,returnFocus;
        int returnTaskId=0;
        Features added=Feature::None;
        bool sourcePinnedBefore=false;
        QString targetPage,targetSubpage;
        QString returnTreeName,returnTreeKey;
    };
    TemporaryView temporaryView;
    struct NavigationSnapshot {
        EditingDepthState editingDepth;
        TemporaryView temporaryView;
        QString activePage,activeSubpage;
        QHash<QString,QString> treePaths;
        QPointer<QWidget> focusWidget;
        int resourceCategoryIndex=0;
        QString resourceSearchText;
        bool sourcePinnedByUser=false;
        QHash<QString,QString> pageSubpageMemory;
        QHash<QString,QStringList> pageSubpageHistory;
    };
    NavigationSnapshot captureNavigationState() const;
    void restoreNavigationState(const NavigationSnapshot &snapshot);
    void scheduleEditingFocus(const QString &focusObject);
    QTreeWidget *primaryTreeFor(const QString &page,const QString &subpage) const;
    QString treeSelectionKey(QTreeWidgetItem *item) const;
    quint64 navigationFocusToken=0;
    bool restoringNavigation=false;
    QWidget *temporaryBar=nullptr;
    QLabel *temporaryLabel=nullptr;
    QToolButton *temporaryReturnButton=nullptr;
    QAction *workfaceCapacityAction=nullptr;
    RuntimeCounters counters;
    std::function<void()> suspendedTaskResume;
    quint64 observedRevision=0;
    bool suppressTransactionCounter=false;
    std::function<void()> updateFindShortcut;
    quint64 usageRevision=~quint64(0);
    quint64 usageResultGeneration=~quint64(0);
    quint64 resultGeneration=0;
    QByteArray usageResultKey;
    QWidget *addPage(QWidget *content,QToolBar *bar);
    void showPage(QWidget *content);
    QWidget *currentPageContent() const{return activeContent;}
    QWidget *buildTasksWorkspace();
    QWidget *buildChartsWorkspace();
    QWidget *buildCalendarWorkspace(std::function<void(QDate)> editDate);
    std::function<void()> refreshProjectCalendar;
    QWidget *buildResourcesWorkspace();
    QWidget *buildCatalogWorkspace();
    QWidget *buildSpaceWorkspace();
    QWidget *buildSiteWorkspace();
    QWidget *buildAnalysisWorkspace();
    QWidget *buildSourceWorkspace();
    void refreshWorkspaceViews();
    QString preferenceKey() const;
    void applyTaskColumnPrefs();
    void applyDepth();
    // Editing depth subsystem
    EditingDepthState editingDepth;
    bool applyingEditingDepth=false;
    bool sourcePinnedByUser=false;
    bool editingDepthCustomDefined=false;
    QString projectUsageSummary;
    QString scheduleEvidenceNote;
    QWidget *editingDepthPanel=nullptr;
    QLabel *editingDepthLabel=nullptr,*editingDepthCurrent=nullptr,*editingDepthStatusLabel=nullptr;
    EditingDepthSlider *editingDepthSlider=nullptr;
    QToolButton *editingDepthCustomButton=nullptr,*editingDepthCompactButton=nullptr;
    QMenu *editingDepthMenu=nullptr;
    QHash<int,QAction *> editingDepthMenuActions;
    QAction *editingDepthSourcePin=nullptr;
    void loadEditingDepthPreferences(const QString &key,bool useCurrentWhenEmpty=false);
    void saveEditingDepthPreferences();
    void saveEditingDepthTo(const QString &key);
    void applyEditingDepthUi(bool persist=false);
    void updateEditingDepthWidgets();
    void updateProjectUsageSummary();
    QString taskConditionSummary(const Activity &task, const text::Input &input) const;
    QVector<SummaryNavigationItem> taskConditionItems(const Activity &task, const text::Input &input) const;
    void updateTaskConditionSummaries();
    void resumeSuspendedTaskDialog();
    void previewEditingDepth(int value);
    void commitEditingDepth(int value);
    void cancelEditingDepthPreview();
    void openEditingDepthCustomDialog();
    void openEditingDepthCompactPopup();
    void openMissingModulesDialog(Feature context=Feature::None);
    QString editingDepthCurrentText() const;
    QString editingDepthPreviewSummary(EditingDepth target) const;
    QString editingDepthPreviewDetails(EditingDepth target) const;
    Features activeFeatures() const {return editingDepth.features();}
    void updateActions();
    void filterIntervals();
    bool ok(const QVector<text::Diagnostic> &errors);
    bool leave();
    void refresh();
    void watch();
    void choose(bool create);
    void editTask(int id=0,std::optional<int> parentId={},QString focus={},bool overlay=false);
    void editRecord(int index);
    void externalChange();
    void reviewMerge(const QByteArray &local,const text::ProjectDocument &external);
    void saveCopy();
    void publish(const text::Input &input,const ScheduleResult &result,const text::Presentation &view);
    void resultDialog(bool save);
    void solve();
    void instantiateTemplate(int id,bool route);
    void showTaskResources(int id);
    void showTaskScheduleReason(int id);
    void resourceRelatedDialog(const QString &resourceId);
    void openAdvancedRecords();
    void closeEvent(QCloseEvent *e) override {if(leave()){if(!path.isEmpty()){auto saved=loadTaskColumns(preferenceKey());for(const auto &def:taskColumnDefs())if(!columnVisible(def.logical,editingDepth.features()))rows->header()->setSectionHidden(def.logical,!saved.visible.contains(def.key));persistTaskColumns(rows,preferenceKey());}setPending(false);source->sync(true);solver.cancel();e->accept();}else e->ignore();}
};
}
