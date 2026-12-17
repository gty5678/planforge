#pragma once
#include "pfl_window.h"
#include "pfl_source_editor.h"
#include "pfl_charts.h"
#include "pfl_solver_process.h"
#include "task_tree.h"
#include "charts/gantt_widget.h"
#include "charts/network_widget.h"
#include "planforge/text/project_document.h"
#include <QCalendarWidget>
#include <QCheckBox>
#include <QCloseEvent>
#include <QFileSystemWatcher>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>

namespace pf::ui {
class TaskItem final:public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    int chartOrder=0;
    bool operator<(const QTreeWidgetItem &other) const override {
        auto *task=dynamic_cast<const TaskItem *>(&other);
        return task?chartOrder<task->chartOrder:QTreeWidgetItem::operator<(other);
    }
};

class PflWindow final:public QMainWindow {
    Q_OBJECT
signals:
    void scheduleStarted();
    void scheduleFinished();
    void scheduleFailed(QString diagnostic);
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
    QMap<int,TaskItem *> taskRows;
    TaskTree *rows=new TaskTree;
    GanttWidget *gantt=new GanttWidget;
    NetworkWidget *network=new NetworkWidget;
    QTabWidget *tabs=new QTabWidget;
    QHash<QWidget *,QWidget *> contentPages,pageContents;
    QWidget *addPage(QWidget *content,QToolBar *bar);
    void showPage(QWidget *content);
    QWidget *currentPageContent() const;
    QString preferenceKey() const;
    void applyDepth();
    void updateActions();
    void filterIntervals();
    bool ok(const QVector<text::Diagnostic> &errors);
    bool leave();
    void refresh();
    void watch();
    void choose(bool create);
    void editTask(int id=0,std::optional<int> parentId={},QString focus={});
    void editRecord(int index);
    void externalChange();
    void reviewMerge(const QByteArray &local,const text::ProjectDocument &external);
    void saveCopy();
    void publish(const text::Input &input,const ScheduleResult &result,const text::Presentation &view);
    void resultDialog(bool save);
    void solve();
    void instantiateTemplate(int id,bool route);
    void closeEvent(QCloseEvent *e) override {if(leave()){setPending(false);source->sync(true);solver.cancel();e->accept();}else e->ignore();}
public:
    explicit PflWindow(QString program={},int watchdogMs=-1);
    int checkEngine();
    bool load(const QString &selected,bool create,bool allowRepair=true);
};
}
