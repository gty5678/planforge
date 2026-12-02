#include "window.h"
#include "ui/appearance.h"
#include "ui/icons.h"
#include "ui/task_tree.h"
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
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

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
        b->setProperty("primary",primary);b->setIcon(actionIcon(icon,primary?"#ffffff":"#315B76"));
        b->setIconSize(QSize(20,20));b->setToolTip(tooltip);b->setAccessibleName(tooltip);
        if(iconOnly)b->setFixedSize(38,38);
        connect(b,&QPushButton::clicked,a,&QAction::trigger);
        connect(a,&QAction::changed,b,[a,b]{b->setEnabled(a->isEnabled());});return b;
    };
    auto *fileMenu=menuBar()->addMenu("文件");
    auto *newFile=action("新建工程…","newProject",[this]{projectFileDialog(0);});newFile->setShortcut(QKeySequence::New);fileMenu->addAction(newFile);
    auto *openFile=action("打开工程…","openProject",[this]{projectFileDialog(1);});openFile->setShortcut(QKeySequence::Open);fileMenu->addAction(openFile);
    auto *saveAs=action("工程另存为…","saveProjectAs",[this]{projectFileDialog(2);});saveAs->setShortcut(QKeySequence::SaveAs);fileMenu->addAction(saveAs);
    auto *saved=action("保存工程（自动保存）","saveProject",[this]{statusBar()->showMessage("所有修改已自动保存到当前工程文件",5000);});saved->setShortcut(QKeySequence::Save);fileMenu->addAction(saved);
    auto *projectRow=new QHBoxLayout;
    projectRow->addWidget(new QLabel("项目工具"));
    auto *project=action("项目设置","projectSettings",[this]{ProjectDialog dialog(database_.projectSettings(),this);if(dialog.exec()==QDialog::Accepted){try{database_.updateSettings(dialog.settings());afterChange();}catch(const std::exception &e){warn(e);}}});
    projectRow->addWidget(button(project,"settings","设置项目日期、工作时段、加班、班组工时上限和排程策略"));
    auto *trades=action("工种与颜色","manageTrades",[this]{if(manageTrades(database_,this))afterChange();});
    projectRow->addWidget(button(trades,"palette","新增、改名、删除工种并设置任务表和横道图颜色"));
    auto *templates=action("作业模板库","manageTemplates",[this]{std::optional<int> scope;auto selected=selectedId();if(selected){auto task=database_.task(*selected);if(task)scope=task->parentId;}TemplateLibraryDialog dialog(database_,this,scope);dialog.exec();if(dialog.changed())afterChange(dialog.createdTask());});
    projectRow->addWidget(button(templates,"templates","维护标准作业模板、模板步骤和模板关系"));
    auto *resources=action("施工资源","manageResources",[this]{if(manageResources(database_,this))afterChange();});
    projectRow->addWidget(button(resources,"resources","维护班组、设备、检查人员及班组上班日历"));
    auto *paths=action("现场空间","managePaths",[this]{PathNetworkDialog dialog(database_,this);dialog.exec();if(dialog.changed())afterChange(dialog.createdTask());});
    projectRow->addWidget(button(paths,"workface","统一维护作业面、空间、路径节点、通行路段和运输路线"));
    action("作业面 / 通行区域","manageSpaces",[this]{if(manageResources(database_,this,true))afterChange();});
    auto *calendar=action("工作日历","manageCalendar",[this]{if(manageCalendar(database_,this))afterChange();});
    projectRow->addWidget(button(calendar,"calendar","维护项目施工日、休息日、节假日和调休日期"));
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
    taskRow->addWidget(button(action("按作业面拆分","splitTask",[this]{splitTaskByWorkfaces();},true),"split","勾选作业面并为每个作业面生成执行任务"));
    taskRow->addWidget(button(action("删除任务","deleteTask",[this]{deleteTask();},true),"delete","删除当前选中的任务及其下级任务"));
    taskRow->addWidget(button(action("约束关系","relations",[this]{RelationsDialog dialog(database_,this);dialog.exec();if(dialog.changed())afterChange();}),"relations","维护任务之间的 FS、SS、FF、SF 约束关系"));
    taskRow->addWidget(button(action("约束总览","constraints",[this]{showConstraints();}),"overview","查看时间、事件、班组、空间、设备和日历约束"));
    taskRow->addWidget(button(action("从模板创建作业","fromTemplate",[this]{createFromTemplate();}),"template_add","从标准作业模板生成完整任务和事件链"));
    taskRow->addWidget(button(action("建立流水关系","createFlow",[this]{createFlow();}),"flow","按相同作业面建立两道工序的交接"));
    depth_=new QComboBox;depth_->setObjectName("treeDepth");depth_->addItem("全部层级",0);for(int n=1;n<=6;++n)depth_->addItem(QStringLiteral("默认展开前 %1 层").arg(n),n);
    depth_->setToolTip("一次性设置任务表的展开深度；之后仍可逐项继续展开或收起");taskRow->addWidget(new QLabel("层级"));taskRow->addWidget(depth_);
    action("全部展开","expandAll",[this]{QSignalBlocker blocker(depth_);depth_->setCurrentIndex(0);tree_->expandAll();});
    taskRow->addWidget(button(action("全部收起","collapseAll",[this]{QSignalBlocker blocker(depth_);depth_->setCurrentIndex(1);tree_->collapseAll();}),"collapse","收起任务表中的全部下级任务"));
    taskRow->addStretch();auto *hint=new QLabel("拖到任务中间成为子任务；拖到行间保持同级");hint->setStyleSheet("color: #687985;");taskRow->addWidget(hint);treeLayout->addLayout(taskRow);
    tree_=new TaskTree;tree_->setObjectName("taskTree");tree_->setHeaderLabels({"任务名称","类型","模板继承","噪音","工种","执行班组","工期（汇总按自然日）","作业面/通行","占用资源","约束开始","计算开始","计算完成","排程原因","备注"});
    tree_->setExpandsOnDoubleClick(false);tree_->header()->setSectionResizeMode(QHeaderView::Interactive);tree_->setAlternatingRowColors(true);tree_->setUniformRowHeights(true);treeLayout->addWidget(tree_,1);tabs->addTab(treePage,"任务表");
    chart_=new GanttWidget;chart_->setObjectName("ganttView");network_=new NetworkWidget;network_->setObjectName("networkView");singleNetwork_=new NetworkWidget(nullptr,NetworkWidget::Style::SingleNode);singleNetwork_->setObjectName("singleNetworkView");
    auto chartPage=[&](ChartView *view,bool network,bool single=false){
        auto *page=new QWidget;auto *layout=new QVBoxLayout(page);layout->setContentsMargins(0,0,0,0);layout->setSpacing(6);auto *row=new QHBoxLayout;row->setContentsMargins(0,0,0,0);
        row->addWidget(new QLabel(network?"时标网络图显示":"横道图显示"));
        if(!network){auto *level=new QComboBox;level->setObjectName("ganttDepth");level->addItem("全部层级",-1);for(int n=0;n<6;++n)level->addItem(QStringLiteral("默认展开前 %1 层").arg(n+1),n);row->addWidget(level);
            row->addWidget(button(action("全部展开","ganttExpand",[this,level]{QSignalBlocker blocker(level);level->setCurrentIndex(0);chart_->expandAll();}),"expand","展开横道图中的全部任务层级"));
            row->addWidget(button(action("全部收起","ganttCollapse",[this,level]{QSignalBlocker blocker(level);level->setCurrentIndex(1);chart_->setMaxDepth(0);}),"collapse","收起横道图中的全部任务层级"));
            row->addWidget(button(action("导出完整横道图图片","exportGantt",[this]{exportChart(false);}),"export","按当前层级、展开状态和缩放比例导出完整横道图图片"));
            connect(level,&QComboBox::currentIndexChanged,view,[this,level]{int depth=level->currentData().toInt();chart_->setMaxDepth(depth<0?std::nullopt:std::optional<int>(depth));});
        }
        auto *critical=new QCheckBox(network?"突出关键路径":"显示关键路径");critical->setObjectName(network?(single?"singleNetworkCriticalPath":"networkCriticalPath"):"ganttCriticalPath");critical->setChecked(network);row->addWidget(critical);
        connect(critical,&QCheckBox::toggled,view,[this,view,network](bool show){if(network)static_cast<NetworkWidget*>(view)->setShowCriticalPath(show);else chart_->setShowCriticalPath(show);});
        if(network)row->addWidget(button(action("导出完整时标网络图",single?"exportSingleNetwork":"exportNetwork",[this,single]{exportChart(true,single);}),"export","导出包含全部活动、时间刻度、逻辑关系和关键路径的 PNG 图片",false,false));
        row->addStretch();row->addWidget(new QLabel("横向缩放"));row->addWidget(new QLabel("缩小"));
        auto *zoom=new QSlider(Qt::Horizontal);zoom->setObjectName(network?(single?"singleNetworkZoom":"networkZoom"):"ganttZoom");zoom->setRange(network?12:20,network?240:960);zoom->setValue(qRound(view->dayWidth()*(network?1:4)));zoom->setFixedWidth(network?240:260);zoom->setPageStep(network?10:8);
        zoom->setToolTip("滚轮缩放；Ctrl＋滚轮上下滚动；Shift＋滚轮左右滚动；按住中键拖动平移");row->addWidget(zoom);row->addWidget(new QLabel("放大"));
        connect(zoom,&QSlider::valueChanged,view,[view,network](int value){view->setDayWidth(value/(network?1.0:4.0));});connect(view,&ChartView::dayWidthChanged,zoom,[zoom,network](double width){QSignalBlocker blocker(zoom);zoom->setValue(qRound(width*(network?1:4)));});
        layout->addLayout(row);auto *legend=new QLabel;legend->setObjectName(network?(single?"singleNetworkLegend":"networkLegend"):"tradeLegend");legend->setWordWrap(true);legend->setStyleSheet("color: #52616b; padding-left: 4px;");layout->addWidget(legend);
        if(single)legend->setText("□ 活动编号　上方：活动名称　下方：工期与时间类型　┄┄▶ FS/SS/FF/SF 逻辑约束　<span style='color:#D32F2F;'>红框：关键活动</span>　浅灰底：非工作日");else if(network)legend->setText("○ 事件编号　━━▶ 工作（上方名称、下方工期）　┄┄▶ 逻辑/搭接约束（FS/SS/FF/SF 与时距）　<span style='color:#D32F2F;'>━━▶ 关键线路</span>　浅灰底：非工作日");else tradeLegend_=legend;
        layout->addWidget(view,1);return page;
    };
    tabs->addTab(chartPage(chart_,false),"横道图");tabs->addTab(chartPage(network_,true),"双代号时标网络图");tabs->addTab(chartPage(singleNetwork_,true,true),"单代号时标网络图");
    auto *central=new QWidget;auto *layout=new QVBoxLayout(central);layout->setContentsMargins(20,16,20,18);layout->addLayout(projectRow);layout->addWidget(tabs,1);setCentralWidget(central);
    deadline_=new QLabel;deadline_->setObjectName("deadlineStatus");statusBar()->addPermanentWidget(deadline_);
    // Preserve C++ history switching without replacing the original project-tool layout.
    history_=new QComboBox;history_->setObjectName("scheduleHistory");history_->setMinimumContentsLength(12);history_->setMaximumWidth(210);history_->setFixedHeight(22);history_->setStyleSheet("QComboBox {padding:0px 4px;font-size:12px;border-radius:2px;}");history_->setToolTip("选择已保存的排程版本");statusBar()->addPermanentWidget(new QLabel("排程版本"));statusBar()->addPermanentWidget(history_);
    connect(tree_,&QTreeWidget::itemSelectionChanged,this,[this]{updateActions();});connect(tree_,&QTreeWidget::itemDoubleClicked,this,[this]{editTask();});
    auto applyTreeDepth=[this]{int limit=depth_->currentData().toInt();refreshing_=true;for(QTreeWidgetItemIterator it(tree_);*it;++it){int depth=0;for(auto *p=(*it)->parent();p;p=p->parent())++depth;(*it)->setExpanded(limit==0 || depth<limit-1);}refreshing_=false;};
    connect(depth_,&QComboBox::currentIndexChanged,this,applyTreeDepth);connect(depth_,&QComboBox::activated,this,applyTreeDepth);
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
    connect(watcher_,&QFutureWatcher<CalculationOutcome>::finished,this,[this]{const auto outcome=watcher_->result();bool success=outcome.saved.has_value();if(success)resultsDirty_=false;refresh();updateActions();if(!success)QMessageBox::warning(this,"排程失败，已保留原当前版本",outcome.error);emit scheduleFinished(success);if(recalculateAgain_){recalculateAgain_=false;recalculate();}});
    refresh();if(database_.projectSettings().autoRecalculate)QTimer::singleShot(0,this,&Window::recalculate);
}
