#pragma once
#include <QMainWindow>
#include <QFutureWatcher>
#include <QSet>
#include "planforge/application.h"
class TaskTree;
class GanttWidget;
class NetworkWidget;
class QComboBox;
class QLabel;
class QAction;
class QLineEdit;
class QPushButton;
struct CalculationOutcome {std::optional<pf::SavedSchedule> saved;QString error;};
class Window:public QMainWindow {
    Q_OBJECT
public:
    explicit Window(const QString &databasePath,QWidget *parent=nullptr);
    ~Window() override;
    void refresh();
    void openProject(const QString &path);
    void saveProjectAs(const QString &path);
    void newProject(const QString &path);
    bool busy() const{return watcher_->isRunning();}
    pf::Database &database(){return database_;}
public slots:
    void recalculate();
signals:
    void scheduleFinished(bool success);
private:
    pf::Database database_;
    QVector<pf::Activity> tasks_;
    QVector<pf::Dependency> dependencies_;
    pf::ScheduleResult result_;
    TaskTree *tree_;
    GanttWidget *chart_;
    NetworkWidget *network_,*singleNetwork_;
    QComboBox *history_,*depth_,*ganttDepth_,*networkDepth_,*singleNetworkDepth_;
    QLabel *finish_,*deadline_,*tradeLegend_;
    QLineEdit *taskSearch_;
    QPushButton *nextTaskMatch_;
    QLabel *taskSearchResult_;
    QFutureWatcher<CalculationOutcome> *watcher_;
    QVector<QAction*> allActions_,selectionActions_;
    std::optional<int> focusAfter_;
    QSet<int> expandAfter_;
    bool recalculateAgain_=false;
    std::atomic_bool cancelRequested_=false;
    QAction *cancelSchedule_=nullptr;
    bool resultsDirty_=false;
    std::optional<int> selectedId() const;
    void afterChange(std::optional<int> focus = std::nullopt, bool recalculateAfterMove = false);
    void updateActions();
    void refreshProjectViews();
    void applyTreeDepth();
    void applyGanttDepth();
    void exportChart(bool network,bool single=false);
    void addTask(bool child);
    void editTask();
    void deleteTask();
    void splitTaskByWorkfaces();
    void createFromTemplate();
    void showConstraints();
    void selectTask(int id);
    void updateTaskSearch(bool jump = false);
    void warn(const std::exception &error);
    void projectFileDialog(int mode);
    void importPflDialog(QString path={});
    void exportPflDialog();
};
