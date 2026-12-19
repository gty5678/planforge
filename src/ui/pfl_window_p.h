#pragma once
#include "pfl_window.h"
#include "editing_depth.h"
#include "editing_depth_slider.h"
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
public:
    static inline const QString ActualsPage=QStringLiteral("actuals");
    enum RecordRole {RecordId=Qt::UserRole,RecordLine,RecordSection,RecordKey};
    static QStringList navigationKey(const text::Record &row);
    struct NavigationTarget {
        QString kind;      // task, event, resource, material, process, space, rule, record
        QString id;        // typed stable identifier (T1, EV2, C1, M1, ...)
        QString subpage;   // optional destination subpage
        QString section;   // optional record section for raw records/rules
        int line=0;        // current-document fallback
        QStringList recordKey; // positional arguments and interval/time for repeated entries
        bool readOnly=false;
        QString sourceTag; // history/archive context; never edits the current project
    };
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
    void navigate(const QString &page,const QString &subpage={});
    void setActiveState(const QString &page,const QString &subpage);
    QWidget *addPage(QWidget *content,QToolBar *bar);
    void showPage(QWidget *content);
    QWidget *currentPageContent() const{return activeContent;}
    QWidget *buildTasksWorkspace();
    QWidget *buildChartsWorkspace();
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
    void previewEditingDepth(int value);
    void commitEditingDepth(int value);
    void cancelEditingDepthPreview();
    void openEditingDepthCustomDialog();
    void openEditingDepthCompactPopup();
    void openMissingModulesDialog(Feature context=Feature::None);
    QString editingDepthCurrentText() const;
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
