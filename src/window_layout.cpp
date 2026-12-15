#include "window.h"
#include "ui/appearance.h"
#include "ui/icons.h"
#include "ui/task_tree.h"
#include "ui/site_dialog.h"
#include "ui/project_dialog.h"
#include "ui/relations_dialog.h"
#include "ui/resource_dialogs.h"
#include "ui/template_library.h"
#include "ui/path_network.h"
#include "charts/gantt_widget.h"
#include "charts/network_widget.h"
#include <QAction>
#include <QMenuBar>
#include <QMenu>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

namespace {
void addExpansionLevels(QComboBox *combo) {
    combo->addItem("全部层级",0);
    for (int levels=1;levels<=6;++levels)
        combo->addItem(QStringLiteral("默认展开前 %1 层").arg(levels),levels);
    combo->setToolTip("默认展开层级随工程自动保存；也可逐项展开或收起");
}
}

void Window::applyTreeDepth() {
    const int levels=depth_->currentData().toInt();
    if (levels==0) {
        tree_->expandAll();
        return;
    }
    tree_->collapseAll();
    if (levels>1) tree_->expandToDepth(levels-2);
}

void Window::applyGanttDepth() {
    const int levels=ganttDepth_->currentData().toInt();
    chart_->setMaxDepth(levels==0 ? std::nullopt : std::optional<int>(levels-1));
}

void Window::refreshProjectViews() {
    resultsDirty_=!database_.currentScheduleRunId() && !database_.scheduleRuns().isEmpty();
    const auto depths=database_.viewExpansionDepths();
    {
        QSignalBlocker treeBlocker(depth_), ganttBlocker(ganttDepth_);
        depth_->setCurrentIndex(depth_->findData(depths.value("task_tree",1)));
        ganttDepth_->setCurrentIndex(ganttDepth_->findData(depths.value("gantt",0)));
    }
    auto restoreNetworkDepth=[&](QComboBox *combo,NetworkWidget *network,const QString &key) {
        const QSignalBlocker blocker(combo);
        combo->setCurrentIndex(combo->findData(depths.value(key,0)));
        network->setVisibleLevels(combo->currentData().toInt());
    };
    restoreNetworkDepth(networkDepth_,network_,"network");
    restoreNetworkDepth(singleNetworkDepth_,singleNetwork_,"single_network");
    refresh();
    applyTreeDepth();
    applyGanttDepth();
}

Window::Window(const QString &path,QWidget *parent):QMainWindow(parent),database_(path) {
    resize(1320,820);setMinimumSize(1000,650);setObjectName("mainWindow");
    setStyleSheet(pythonApplicationStyle());setWindowIcon(applicationIcon());
    watcher_=new QFutureWatcher<CalculationOutcome>(this);
    auto action=[&](const QString &label,const QString &name,auto callback,bool selected=false){
        auto *a=new QAction(label,this);a->setObjectName(name);allActions_.append(a);
        if(selected)selectionActions_.append(a);connect(a,&QAction::triggered,this,callback);return a;
    };
    auto button=[&](QAction *a,const QString &icon,const QString &tooltip,bool primary=false,bool iconOnly=true){
        auto *b=new QPushButton(iconOnly?QString():a->text());b->setObjectName(a->objectName()+"Button");
        b->setProperty("primary",primary);
        if(!icon.isEmpty()){
            b->setIcon(actionIcon(icon,primary?"#ffffff":"#315B76"));
            b->setIconSize(QSize(20,20));
        }
        b->setToolTip(tooltip);b->setAccessibleName(tooltip);
        if(iconOnly)b->setFixedSize(38,38);
        connect(b,&QPushButton::clicked,a,&QAction::trigger);
        connect(a,&QAction::changed,b,[a,b]{b->setEnabled(a->isEnabled());});return b;
    };
    auto *fileMenu=menuBar()->addMenu("文件");
    auto *newFile=action("新建工程…","newProject",[this]{projectFileDialog(0);});newFile->setShortcut(QKeySequence::New);fileMenu->addAction(newFile);
    auto *openFile=action("打开工程…","openProject",[this]{projectFileDialog(1);});openFile->setShortcut(QKeySequence::Open);fileMenu->addAction(openFile);
    auto *saveAs=action("工程另存为…","saveProjectAs",[this]{projectFileDialog(2);});saveAs->setShortcut(QKeySequence::SaveAs);fileMenu->addAction(saveAs);
    auto *saved=action("保存工程（自动保存）","saveProject",[this]{statusBar()->showMessage("所有修改已自动保存到当前工程文件",5000);});saved->setShortcut(QKeySequence::Save);fileMenu->addAction(saved);
    fileMenu->addSeparator();
    fileMenu->addAction(action("导入 PFL…","importPfl",[this]{importPflDialog();}));
    auto *exportPfl=action("导出 .PFL…","exportPfl",[this]{exportPflDialog();});
    fileMenu->addAction(exportPfl);
    auto *projectRow=new QHBoxLayout;
    projectRow->addWidget(new QLabel("项目工具"));
    auto *project=action("项目设置","projectSettings",[this]{ProjectDialog dialog(database_.projectSettings(),this);if(dialog.exec()==QDialog::Accepted){try{database_.updateSettings(dialog.settings());afterChange();}catch(const std::exception &e){warn(e);}}});
    projectRow->addWidget(button(project,"settings","设置项目日期、工作时段、加班、班组工时上限和排程策略"));
    auto *trades=action("工种与颜色","manageTrades",[this]{if(manageTrades(database_,this))afterChange();});
    projectRow->addWidget(button(trades,"palette","新增、改名、删除工种并设置任务表和横道图颜色"));
    auto *templates=action("工序库","manageTemplates",[this]{std::optional<int> scope;auto selected=selectedId();if(selected){auto task=database_.task(*selected);if(task)scope=task->parentId;}TemplateLibraryDialog dialog(database_,this,scope);dialog.exec();if(dialog.changed())afterChange(dialog.createdTask());});
    projectRow->addWidget(button(templates,"templates","维护标准作业模板、模板步骤和模板关系"));
    auto *resources=action("施工资源","manageResources",[this]{if(manageResources(database_,this))afterChange();});
    projectRow->addWidget(button(resources,"resources","维护班组、设备、检查人员及班组上班日历"));
    auto *paths=action("现场空间","managePaths",[this]{PathNetworkDialog dialog(database_,this);dialog.exec();if(dialog.changed())afterChange(dialog.createdTask());});
    projectRow->addWidget(button(paths,"workface","统一维护作业面、空间、路径节点、通行路段和运输路线"));
    action("作业面 / 通行区域","manageSpaces",[this]{if(manageResources(database_,this,true))afterChange();});
    auto *calendar=action("工作日历","manageCalendar",[this]{if(manageCalendar(database_,this))afterChange();});
    projectRow->addWidget(button(calendar,"calendar","维护项目施工日、休息日、节假日和调休日期"));
    projectRow->addWidget(button(exportPfl,{},"将当前工程的排程输入、现场记录和历史偏好导出为 .pfl 文本",false,false));
    projectRow->addStretch();
    auto *recalculateAction=action("重新排期","recalculate",[this]{recalculate();});
    auto *recalculateButton=button(recalculateAction,"refresh","按照当前工序关系、班组、作业面和路径约束重新排期",true,false);
    recalculateButton->setFixedHeight(48);projectRow->addWidget(recalculateButton);
    finish_=new QLabel("项目预计完成\n—");finish_->setObjectName("projectFinish");finish_->setAlignment(Qt::AlignCenter);finish_->setMinimumWidth(235);finish_->setFixedHeight(48);projectRow->addWidget(finish_);

    auto *tabs=new QTabWidget;tabs->setObjectName("contentTabs");tabs->setDocumentMode(true);
    tabs->setToolTip("在任务明细表、横道图和时标网络图之间切换");
    auto *treePage=new QWidget;auto *treeLayout=new QVBoxLayout(treePage);treeLayout->setContentsMargins(0,0,0,0);treeLayout->setSpacing(6);
    auto *taskRow=new QHBoxLayout;taskRow->setContentsMargins(0,0,0,0);taskRow->addWidget(new QLabel("任务操作"));
    taskRow->addWidget(button(action("新增任务/事件","addTask",[this]{addTask(false);}),"task_add","新增任务或事件；有选中任务时新增同级任务",true));
    taskRow->addWidget(button(action("新增子任务","addChild",[this]{addTask(true);},true),"subtask_add","在当前选中任务下新增子任务"));
    action("编辑任务/事件","editTask",[this]{editTask();},true);
    auto *siteMenu=menuBar()->addMenu("现场");
    cancelSchedule_=siteMenu->addAction("取消本次排程",this,[this]{cancelRequested_=true;recalculateAgain_=false;});
    cancelSchedule_->setEnabled(false);
    siteMenu->addAction(action("空间、材料与时间线…","siteConditions",[this]{
        try{if(editSite(this,database_))afterChange();}catch(const std::exception &error){warn(error);}
    }));
    siteMenu->addAction(action("所选任务工期与生产率…","production",[this]{
        try{if(auto id=selectedId();id && editProduction(this,database_,*id))afterChange(*id);}catch(const std::exception &error){warn(error);}
    },true));
    siteMenu->addAction(action("所选任务资源占用…","occupancy",[this]{
        try{if(auto id=selectedId();id && editOccupancy(this,database_,*id))afterChange(*id);}catch(const std::exception &error){warn(error);}
    },true));
    siteMenu->addAction(action("填报所选任务实绩…","execution",[this]{
        try{if(auto id=selectedId();id && editExecution(this,database_,*id))afterChange(*id);}catch(const std::exception &error){warn(error);}
    },true));
    taskRow->addWidget(button(action("按作业面拆分","splitTask",[this]{splitTaskByWorkfaces();},true),"split","勾选作业面并为每个作业面生成执行任务"));
    taskRow->addWidget(button(action("删除任务","deleteTask",[this]{deleteTask();},true),"delete","删除当前选中的任务及其下级任务"));
    taskRow->addWidget(button(action("约束关系","relations",[this]{RelationsDialog dialog(database_,this);dialog.exec();if(dialog.changed())afterChange();}),"relations","维护任务和事件之间的完成后开始（FS）关系"));
    taskRow->addWidget(button(action("约束总览","constraints",[this]{showConstraints();}),"overview","查看时间、事件、班组、空间、设备和日历约束"));
    taskRow->addWidget(button(action("从工序创建任务","fromTemplate",[this]{createFromTemplate();}),"template_add","按所选工序生成现场任务"));
    depth_=new QComboBox;depth_->setObjectName("treeDepth");addExpansionLevels(depth_);
    taskRow->addWidget(new QLabel("层级"));taskRow->addWidget(depth_);
    action("全部展开","expandAll",[this]{if(depth_->currentIndex()==0)applyTreeDepth();else depth_->setCurrentIndex(0);});
    taskRow->addWidget(button(action("全部收起","collapseAll",[this]{if(depth_->currentIndex()==1)applyTreeDepth();else depth_->setCurrentIndex(1);}),"collapse","收起任务表中的全部下级任务"));
    taskRow->addStretch();
    taskSearch_ = new QLineEdit;
    taskSearch_->setObjectName("taskSearch");
    taskSearch_->setAccessibleName("搜索任务");
    taskSearch_->setPlaceholderText("输入任务名称");
    taskSearch_->setClearButtonEnabled(true);
    taskSearch_->setMinimumWidth(125);
    taskSearch_->setMaximumWidth(240);
    taskRow->addWidget(taskSearch_, 1);
    nextTaskMatch_ = new QPushButton("定位下一条");
    nextTaskMatch_->setObjectName("nextTaskMatch");
    taskRow->addWidget(nextTaskMatch_);
    taskSearchResult_ = new QLabel;
    taskSearchResult_->setObjectName("taskSearchResult");
    taskRow->addWidget(taskSearchResult_);
    treeLayout->addLayout(taskRow);

    tree_=new TaskTree;tree_->setObjectName("taskTree");tree_->setHeaderLabels({"任务名称","类型","所属工序 / 模板","噪音","工种","执行班组","工期（汇总按自然日）","作业面/通行","占用资源","约束开始","计算开始","计算完成","排程原因","备注"});
    tree_->setToolTip("左键拖动任务：拖到行间排序，拖到行中成为子任务");
    tree_->setExpandsOnDoubleClick(false);tree_->header()->setSectionResizeMode(QHeaderView::Interactive);tree_->setAlternatingRowColors(true);tree_->setUniformRowHeights(true);treeLayout->addWidget(tree_,1);tabs->addTab(treePage,"任务表");
    connect(taskSearch_, &QLineEdit::textChanged, this, [this] { updateTaskSearch(); });
    connect(taskSearch_, &QLineEdit::returnPressed, this, [this] { updateTaskSearch(true); });
    connect(nextTaskMatch_, &QPushButton::clicked, this, [this] { updateTaskSearch(true); });
    auto *findTask = new QShortcut(QKeySequence::Find, this);
    connect(findTask, &QShortcut::activated, this, [this, tabs, treePage] {
        tabs->setCurrentWidget(treePage);
        taskSearch_->setFocus();
        taskSearch_->selectAll();
    });
    chart_=new GanttWidget;chart_->setObjectName("ganttView");network_=new NetworkWidget;network_->setObjectName("networkView");singleNetwork_=new NetworkWidget(nullptr,NetworkWidget::Style::SingleNode);singleNetwork_->setObjectName("singleNetworkView");
    auto chartPage=[&](ChartView *view,bool network,bool single=false){
        auto *page=new QWidget;auto *layout=new QVBoxLayout(page);layout->setContentsMargins(0,0,0,0);layout->setSpacing(6);auto *row=new QHBoxLayout;row->setContentsMargins(0,0,0,0);
        row->addWidget(new QLabel(network?"时标网络图显示":"横道图显示"));
        if(!network){ganttDepth_=new QComboBox;ganttDepth_->setObjectName("ganttDepth");addExpansionLevels(ganttDepth_);row->addWidget(ganttDepth_);
            row->addWidget(button(action("全部展开","ganttExpand",[this]{if(ganttDepth_->currentIndex()==0)applyGanttDepth();else ganttDepth_->setCurrentIndex(0);}),"expand","展开横道图中的全部任务层级"));
            row->addWidget(button(action("全部收起","ganttCollapse",[this]{if(ganttDepth_->currentIndex()==1)applyGanttDepth();else ganttDepth_->setCurrentIndex(1);}),"collapse","收起横道图中的全部任务层级"));
            row->addWidget(button(action("导出完整横道图图片","exportGantt",[this]{exportChart(false);}),"export","按当前显示设置导出完整横道图图片"));
            auto *milestones=new QCheckBox("显示里程碑");
            milestones->setObjectName("ganttShowMilestones");
            row->addWidget(milestones);
            connect(milestones,&QCheckBox::toggled,chart_,&GanttWidget::setShowMilestones);
        } else {
            auto *combo=new QComboBox;
            combo->setObjectName(single?"singleNetworkDepth":"networkDepth");
            combo->addItem("全部层级",0);
            for (int levels=1;levels<=6;++levels)
                combo->addItem(QStringLiteral("显示前 %1 层").arg(levels),levels);
            combo->setToolTip("更深层级归并到汇总任务，选择随工程自动保存");
            row->addWidget(combo);
            if (single) singleNetworkDepth_=combo;
            else networkDepth_=combo;
        }
        auto *critical=new QCheckBox(network?"突出关键路径":"显示关键路径");critical->setToolTip("按本次求解的控制约束回溯，未计算 CPM 总时差或自由时差");critical->setObjectName(network?(single?"singleNetworkCriticalPath":"networkCriticalPath"):"ganttCriticalPath");critical->setChecked(network);row->addWidget(critical);
        connect(critical,&QCheckBox::toggled,view,[this,view,network](bool show){if(network)static_cast<NetworkWidget*>(view)->setShowCriticalPath(show);else chart_->setShowCriticalPath(show);});
        if(network)row->addWidget(button(action("导出完整时标网络图",single?"exportSingleNetwork":"exportNetwork",[this,single]{exportChart(true,single);}),"export","按当前层级、关键路径和缩放设置导出完整 PNG 图片",false,false));
        row->addStretch();row->addWidget(new QLabel("横向缩放"));row->addWidget(new QLabel("缩小"));
        auto *zoom=new QSlider(Qt::Horizontal);zoom->setObjectName(network?(single?"singleNetworkZoom":"networkZoom"):"ganttZoom");zoom->setRange(network?12:20,network?240:960);zoom->setValue(qRound(view->dayWidth()*(network?1:4)));zoom->setFixedWidth(network?240:260);zoom->setPageStep(network?10:8);
        zoom->setToolTip("滚轮缩放；Ctrl＋滚轮上下滚动；Shift＋滚轮左右滚动；按住中键拖动平移");row->addWidget(zoom);row->addWidget(new QLabel("放大"));
        connect(zoom,&QSlider::valueChanged,view,[view,network](int value){view->setDayWidth(value/(network?1.0:4.0));});connect(view,&ChartView::dayWidthChanged,zoom,[zoom,network](double width){QSignalBlocker blocker(zoom);zoom->setValue(qRound(width*(network?1:4)));});
        layout->addLayout(row);auto *legend=new QLabel;legend->setObjectName(network?(single?"singleNetworkLegend":"networkLegend"):"tradeLegend");legend->setWordWrap(true);legend->setStyleSheet("color: #52616b; padding-left: 4px;");layout->addWidget(legend);
        if(single)legend->setText("□ 活动编号　上方：活动名称　下方：工期与时间类型　┄┄▶ 完成后开始（FS）　<span style='color:#D32F2F;'>红框：关键活动</span>　浅灰底：非工作日");else if(network)legend->setText("○ 事件编号　━━▶ 工作（上方名称、下方工期）　┄┄▶ 完成后开始（FS）及间隔　<span style='color:#D32F2F;'>━━▶ 关键线路</span>　浅灰底：非工作日");else tradeLegend_=legend;
        layout->addWidget(view,1);return page;
    };
    tabs->addTab(chartPage(chart_,false),"横道图");tabs->addTab(chartPage(network_,true),"双代号时标网络图");tabs->addTab(chartPage(singleNetwork_,true,true),"单代号时标网络图");
    auto *central=new QWidget;auto *layout=new QVBoxLayout(central);layout->setContentsMargins(20,16,20,18);layout->addLayout(projectRow);layout->addWidget(tabs,1);setCentralWidget(central);
    deadline_=new QLabel;deadline_->setObjectName("deadlineStatus");statusBar()->addPermanentWidget(deadline_);
    // Preserve C++ history switching without replacing the original project-tool layout.
    history_=new QComboBox;history_->setObjectName("scheduleHistory");history_->setMinimumContentsLength(12);history_->setMaximumWidth(210);history_->setFixedHeight(22);history_->setStyleSheet("QComboBox {padding:0px 4px;font-size:12px;border-radius:2px;}");history_->setToolTip("选择已保存的排程版本");statusBar()->addPermanentWidget(new QLabel("排程版本"));statusBar()->addPermanentWidget(history_);
    connect(tree_,&QTreeWidget::itemSelectionChanged,this,[this]{updateActions();});connect(tree_,&QTreeWidget::itemDoubleClicked,this,[this]{editTask();});
    auto saveExpansionLevel=[this](QComboBox *combo,const QString &view,auto apply) {
        connect(combo,&QComboBox::currentIndexChanged,this,[this,combo,view,apply](int index) {
            if (index<0) return;
            try {
                database_.setViewExpansionDepth(view,combo->itemData(index).toInt());
            } catch (const std::exception &e) {
                statusBar()->showMessage(QStringLiteral("显示层级保存失败：%1").arg(QString::fromUtf8(e.what())),5000);
            }
            apply();
        });
    };
    saveExpansionLevel(depth_,"task_tree",[this]{applyTreeDepth();});
    saveExpansionLevel(ganttDepth_,"gantt",[this]{applyGanttDepth();});
    connect(depth_,&QComboBox::activated,this,&Window::applyTreeDepth);
    connect(ganttDepth_,&QComboBox::activated,this,&Window::applyGanttDepth);
    saveExpansionLevel(networkDepth_,"network",[this]{network_->setVisibleLevels(networkDepth_->currentData().toInt());});
    saveExpansionLevel(singleNetworkDepth_,"single_network",[this]{singleNetwork_->setVisibleLevels(singleNetworkDepth_->currentData().toInt());});
    tree_->moveRequested=[this](int id,std::optional<int> parentId,std::optional<int> before){
        auto *parent=tree_->invisibleRootItem();
        if(parentId) {
            for(QTreeWidgetItemIterator it(tree_);*it;++it) {
                if((*it)->data(0,Qt::UserRole).toInt()==*parentId) {
                    parent=*it;
                    break;
                }
            }
        }
        QVector<int> displayedSiblings;
        for(int i=0;i<parent->childCount();++i) displayedSiblings.append(parent->child(i)->data(0,Qt::UserRole).toInt());
        try {
            database_.moveTask(id,parentId,before,displayedSiblings);
            afterChange(id,true);
        } catch(const std::exception &e) {
            warn(e);
            refresh();
        }
    };
    connect(history_,&QComboBox::currentIndexChanged,this,[this](int index){if(index<0)return;try{database_.setCurrentScheduleRun(history_->itemData(index).toInt());refresh();}catch(const std::exception &e){warn(e);}});
    connect(watcher_,&QFutureWatcher<CalculationOutcome>::finished,this,[this]{const auto outcome=watcher_->result();bool success=outcome.saved && outcome.saved->runId>0;if(success)resultsDirty_=false;refresh();updateActions();if(!outcome.saved)QMessageBox::warning(this,"排程失败，已保留原当前版本",outcome.error);
        else if(outcome.saved->result.status==pf::ScheduleStatus::Cancelled)statusBar()->showMessage("已取消排程，保留原版本",5000);
        else if(success && (outcome.saved->result.termination.endsWith("_limit") || outcome.saved->result.termination=="timeout"))
            statusBar()->showMessage("达到排程搜索预算，已保存通过校验的方案",8000);
        else if(!success){
            const auto &result=outcome.saved->result;QStringList messages;
            if(result.termination.endsWith("_limit") || result.termination=="timeout")
                messages<<"达到排程搜索预算，未发布。";
            for(const auto &issues:result.violations)messages+=issues;
            for(int id:result.pendingTaskIds)messages<<QString::number(id)+"："+result.reasons.value(id);
            QMessageBox::information(this,result.status==pf::ScheduleStatus::Diagnostic?"需求诊断（不可执行，未发布）":"约束冲突（未发布）",messages.isEmpty()?"未发现超额需求":messages.join("\n"));
        }emit scheduleFinished(success);if(recalculateAgain_){recalculateAgain_=false;recalculate();}});
    refreshProjectViews();if(database_.projectSettings().autoRecalculate)QTimer::singleShot(0,this,&Window::recalculate);
}
