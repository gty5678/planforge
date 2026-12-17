#include "pfl_compare_dialog.h"
#include <QScopedValueRollback>
#include "pfl_window_p.h"
#include "pfl_forms.h"
#include "pfl_tools.h"
#include "pfl_history.h"
#include "pfl_charts.h"
#include "appearance.h"
#include "icons.h"
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QProgressBar>
#include <QToolButton>
#include <QSplitter>
#include <QFormLayout>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QTimeZone>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QStatusBar>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QPushButton>
#include <QApplication>

namespace pf::ui {
void PflWindow::instantiateTemplate(int id,bool route){
    auto input=doc.snapshot();
    if(!input)return;
    auto original=context();
    auto initial=route?input->catalog.routes[id].name:input->catalog.processes[id].name;
    QDialog options(this);
    options.setWindowTitle("实例参数");
    QFormLayout layout(&options);
    QLineEdit label(initial);
    layout.addRow("实例名称",&label);
    QComboBox parent;
    parent.addItem("顶层",0);
    for(const auto &task:input->model.tasks)if(task.type!=ActivityType::Milestone)
        parent.addItem(text::activityId(task)+" "+task.name,task.id);
    layout.addRow("上级任务",&parent);
    QCheckBox limit("指定最早开始");
    QDateTimeEdit earliest;
    earliest.setTimeZone(input->model.projectStart.timeZone());
    earliest.setDisplayFormat("yyyy-MM-dd HH:mm:ss.zzz");
    earliest.setDateTime(input->model.projectStart);
    earliest.setCalendarPopup(true);
    earliest.setEnabled(false);
    connect(&limit,&QCheckBox::toggled,&earliest,&QWidget::setEnabled);
    layout.addRow(&limit,&earliest);
    QCheckBox one("只创建一个工序任务");
    if(!route)layout.addRow(&one);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    connect(&buttons,&QDialogButtonBox::accepted,&options,&QDialog::accept);
    connect(&buttons,&QDialogButtonBox::rejected,&options,&QDialog::reject);
    layout.addRow(&buttons);
    if(options.exec()!=QDialog::Accepted || original!=context())return;
    auto name=label.text();
    if(name.trimmed().isEmpty())return;
    auto draft=doc;
    auto parentId=parent.currentData().toInt();
    if(!ok(draft.instantiate(id,route,name,parentId?std::optional<int>(parentId):std::nullopt,
                             limit.isChecked()?earliest.dateTime():QDateTime(),one.isChecked())))return;
    QStringList summary;
    auto preview=*draft.snapshot();
    for(const auto &a:preview.model.tasks)if(!input->locations.contains(a.id)){
        auto line=text::activityId(a)+" "+a.name;
        if(a.routeTemplateId)line+=" · "+input->catalog.routes[*a.routeTemplateId].name;
        for(auto q:a.requirements)line+=" R"+QString::number(q.resourceId);
        summary<<line;
    }
    for(const auto &d:preview.model.dependencies)if(!input->locations.contains(d.successor))
        summary<<QString("%1 → %2  %3").arg(d.predecessor).arg(d.successor).arg(d.sourceType);
    QMessageBox prompt(QMessageBox::Question,"实例预览",QString("确认创建 %1？").arg(name),QMessageBox::Ok|QMessageBox::Cancel,this);
    previewDiff(prompt,doc.bytes(),draft.bytes(),summary);
    if(prompt.exec()==QMessageBox::Ok && original==context())acceptPreview(this,doc,std::move(draft));
}

QWidget *PflWindow::addPage(QWidget *content,QToolBar *bar){
    auto *page=new QWidget;
    auto *layout=new QVBoxLayout(page);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(0);
    layout->addWidget(bar);
    layout->addWidget(content,1);
    pageContents.insert(page,content);
    contentPages.insert(content,page);
    return page;
}

void PflWindow::showPage(QWidget *content){tabs->setCurrentWidget(contentPages.value(content,content));}

QWidget *PflWindow::currentPageContent() const{return pageContents.value(tabs->currentWidget(),tabs->currentWidget());}

PflWindow::PflWindow(QString program,int watchdogMs):solver(program,watchdogMs){
    solver.solveStarted=[this]{emit scheduleStarted();};
    setWindowIcon(applicationIcon());
    setStyleSheet(pythonApplicationStyle()+QStringLiteral(
        "QToolBar { background:#f4f6f8; border:none; spacing:3px; padding:2px; }"
        "QToolButton { background:white; border:1px solid #c5d0d8; border-radius:4px; padding:3px 6px; font-size:13px; }"
        "QToolButton:hover { background:#e2eff9; } QToolButton:checked { background:#cce5f7; }"
        "QToolButton:disabled { background:#eceff1; color:#9aa5ab; }"
        "QToolButton#primary { background:#2374ab; color:white; padding:4px 10px; font-weight:600; }"
        "QToolBar QLineEdit, QToolBar QSpinBox { font-size:13px; padding:3px 5px; }"
        "QTreeWidget::item { min-height:26px; }"));
    setContentsMargins(12,6,12,8);
    tabs->setObjectName("contentTabs");
    setWindowTitle("Planforge");
    setCentralWidget(tabs);
    state->setObjectName("scheduleState");
    auto *busy=new QProgressBar;
    busy->setRange(0,0);
    busy->setFixedWidth(80);
    statusBar()->addPermanentWidget(busy);
    busy->hide();
    solver.progress=[this](QString label){state->setText(label);};
    statusBar()->addPermanentWidget(state);
    rows->setObjectName("taskTree");
    resourcesView->setObjectName("resourceTree");
    resourcesView->setHeaderLabels({"编号","名称","类别","容量","技能","启用","备注"});
    rows->setAlternatingRowColors(true);
    rows->setUniformRowHeights(true);
    rows->setHeaderLabels({"编号","名称","工期（分钟）","开始","完成","原因","类型","工种","噪音","备注","班组","工序","状态","约束开始","作业面/通行","占用资源"});
    rows->setTreePosition(1);
    rows->header()->setSortIndicatorShown(false);
    rows->setExpandsOnDoubleClick(false);
    int visual=0;
    for(int logical:{1,6,11,8,7,10,2,14,15,13,3,4,5,9,12,0})
        rows->header()->moveSection(rows->header()->visualIndex(logical),visual++);
    for(int column:{3,4,13,14,15})rows->setColumnWidth(column,175);
    rows->setColumnWidth(1,225);
    rows->setColumnWidth(5,290);
    rows->setColumnWidth(8,68);
    crewCalendar->setHeaderLabels({"班组","任务","开始","结束","来源"});
    crewCalendar->setSortingEnabled(true);
    for(int column:{1,2,3})crewCalendar->setColumnWidth(column,190);
    gantt->setObjectName("gantt");
    network->setObjectName("doubleArrow");
    single->setObjectName("singleNode");
    auto *taskBar=new QToolBar("任务",this);
    taskBar->setObjectName("taskBar");
    taskBar->setMovable(false);
    taskBar->setIconSize(QSize(16,16));
    QHash<ChartView *,QToolBar *> chartBars;
    for(auto *chart:QList<ChartView *>{gantt,network,single}){
        auto *controls=new QToolBar(chart->objectName(),this);
        controls->setObjectName(chart->objectName()+"Controls");
        controls->setMovable(false);
        controls->setIconSize(QSize(16,16));
        chartBars.insert(chart,controls);
    }
    tabs->addTab(addPage(rows,taskBar),"任务");
    tabs->addTab(addPage(gantt,chartBars.value(gantt)),"横道图");
    tabs->addTab(addPage(network,chartBars.value(network)),"双代号时标网络图");
    tabs->addTab(addPage(single,chartBars.value(single)),"单代号时标网络图");
    auto *resourceBar=new QToolBar("施工资源",this);
    resourceBar->setObjectName("resourceBar");
    tabs->addTab(addPage(resourcesView,resourceBar),"施工资源");
    records->setHeaderLabels({"分区","字段"});
    records->setColumnWidth(0,220);
    tabs->addTab(records,"工程记录");
    auto *crewPage=new QSplitter;
    auto *left=new QWidget;
    auto *panel=new QVBoxLayout(left);
    panel->addWidget(crewMonth);
    panel->addWidget(filterCrew);
    panel->addStretch();
    crewPage->addWidget(left);
    crewPage->addWidget(crewCalendar);
    crewPage->setStretchFactor(1,1);
    tabs->addTab(crewPage,"班组工作区间");
    connect(filterCrew,&QCheckBox::toggled,this,[this]{filterIntervals();});
    connect(crewMonth,&QCalendarWidget::selectionChanged,this,[this]{filterIntervals();});
    timeline->setHeaderLabels({"时刻","事件或冲突","来源","资源 / 材料","任务","数量或阻塞详情"});
    timeline->setSortingEnabled(true);
    timeline->sortItems(0,Qt::AscendingOrder);
    for(int c:{0,1,2})timeline->setColumnWidth(c,190);
    auto *timePage=new QWidget;
    auto *timeLayout=new QVBoxLayout(timePage);
    auto *query=timelineFilter;
    query->setPlaceholderText("查询事件、任务、材料或阻塞原因");
    timeLayout->addWidget(query);
    timeLayout->addWidget(timeline);
    connect(query,&QLineEdit::textChanged,this,[this](const QString &needle){
        for(int i=0;i<timeline->topLevelItemCount();++i){
            auto *row=timeline->topLevelItem(i);
            QStringList fields;
            for(int c=0;c<timeline->columnCount();++c)fields<<row->text(c);
            row->setHidden(!fields.join(" ").contains(needle,Qt::CaseInsensitive));
        }
    });
    tabs->addTab(timePage,"现场时间线与冲突");
    tabs->addTab(analysis,"排程分析");
    tabs->addTab(source,"PFL 源码");
    source->history=[this](bool undo){
        if(undo?doc.undo():doc.redo())refresh();
    };
    auto showSource=[this](text::Record r){
        source->sync();
        if(!source->locateRecord(r)){statusBar()->showMessage("尚未应用或无法唯一定位",5000);return;}
        showPage(source);
    };
    auto revealResource=[this,resourceBar](QTreeWidgetItem *item){
        if(item->isHidden()){
            resourceBar->findChild<QLineEdit *>("resourceSearch")->clear();
            resourceBar->findChild<QComboBox *>("resourceCategory")->setCurrentIndex(0);
        }
        showPage(resourcesView);
        resourcesView->setCurrentItem(item);
        resourcesView->scrollToItem(item);
    };
    source->navigate=[this,showSource,revealResource](const text::Record &r){
        if(editing)return;
        auto s=r.at.section,id=r.at.entity;
        if(s=="TASKS" || s=="EVENTS"){
            auto item=taskRows.value(id.mid(s=="EVENTS"?2:1).toInt());
            if(!item)return;
            for(auto p=item->parent();p;p=p->parent())p->setExpanded(true);
            showPage(rows);rows->setCurrentItem(item);rows->scrollToItem(item);
        }else if(s=="RESOURCES"){
            for(int i=0;i<resourcesView->topLevelItemCount();++i){
                auto item=resourcesView->topLevelItem(i);
                if(item->data(0,Qt::UserRole).toString()!=id)continue;
                revealResource(item);return;
            }
            statusBar()->showMessage("推导资源池中没有独立条目",5000);
        }else if(s=="PROCESSES" || s=="DEPENDENCIES"){
            QScopedValueRollback lock(editing,true);
            manage(this,doc,s,{},r.at.line,showSource);
        }else{
            showPage(records);
            for(int i=0;i<doc.records().size();++i)if(doc.records()[i].at.line==r.at.line)records->setCurrentItem(records->topLevelItem(i));
        }
    };
    for(auto view:QList<QTreeWidget *>{rows,resourcesView,records}){
        view->setContextMenuPolicy(Qt::ActionsContextMenu);
        view->addAction("定位 PFL 源码",this,[this,view,showSource]{
            auto item=view->currentItem();
            if(!item)return;
            if(view==records){
                int i=records->indexOfTopLevelItem(item);
                if(i>=0 && i<doc.records().size())showSource(doc.records()[i]);
                return;
            }
            auto key=item->data(0,Qt::UserRole);
            for(const auto &r:doc.records()){
                if(view==resourcesView && r.at.section=="RESOURCES" && r.at.entity==key.toString()){showSource(r);return;}
                if(view==rows && (r.at.section=="TASKS" || r.at.section=="EVENTS") &&
                    r.at.entity.mid(r.at.section=="EVENTS"?2:1).toInt()==key.toInt()){showSource(r);return;}
            }
            statusBar()->showMessage("由规则生成或无法唯一定位",5000);
        })->setObjectName("locateSource");
    }
    // Use the same hit regions as chart tooltips, and reject overlapping nodes.
    for(auto chart:QList<ChartView *>{gantt,network,single}){
        chart->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(chart,&QWidget::customContextMenuRequested,this,[this,chart](QPoint p){
            if(!current || !chart->isEnabled())return;
            int id=0;
            int y=p.y()+chart->verticalScrollBar()->value();
            if(chart==gantt && p.y()>=GanttWidget::HeaderHeight){
                int i=(y-GanttWidget::HeaderHeight)/GanttWidget::RowHeight;
                auto visible=gantt->visibleRows();
                if(i>=0 && i<visible.size())id=visible[i].id;
            }else if(chart!=gantt && p.y()>=NetworkWidget::HeaderHeight){
                auto nodes=static_cast<NetworkWidget *>(chart)->nodeGeometry();
                QPoint point(p.x()+chart->horizontalScrollBar()->value(),y);
                for(auto [task,node]:nodes.asKeyValueRange())if(node.body.adjusted(-5,-6,5,6).contains(point)){
                    if(id){statusBar()->showMessage("多个对象重叠，请从任务树定位",5000);return;}
                    id=task;
                }
            }
            if(!id)return;
            for(const auto &r:doc.records())if((r.at.section=="TASKS" || r.at.section=="EVENTS") &&
                r.at.entity.mid(r.at.section=="EVENTS"?2:1).toInt()==id){
                auto destination=source->target(r);
                QMenu menu(this);
                auto action=menu.addAction("定位 PFL 源码");
                if(menu.exec(chart->viewport()->mapToGlobal(p))==action){
                    if(source->locate(destination))showPage(source);
                    else statusBar()->showMessage("工程已改变或无法唯一定位",5000);
                }
                return;
            }
        });
    }
    source->commit=[this]{applyDraft();};
    source->renamed=[this]{refresh();};
    source->discard=[this]{source->sync(true);};
    analysis->setObjectName("scheduleAnalysis");
    connect(analysis,&QTreeWidget::itemActivated,this,[this,revealResource](QTreeWidgetItem *item,int column){
        auto resource=item->data(3,Qt::UserRole).toString();
        if(column==3 && !resource.isEmpty()){
            auto found=resourcesView->findItems(resource,Qt::MatchExactly);
            if(!found.empty()){revealResource(found.first());return;}
        }
        auto key=item->data(0,Qt::UserRole).toString();
        for(auto *task:taskRows)if(task->text(0)==key){
            showPage(rows);rows->setCurrentItem(task);rows->scrollToItem(task);return;
        }
    });
    auto *files=menuBar()->addMenu("文件");
    auto run=[this](auto action,bool targeted=false){
        if(editing || !resolveDraft(targeted))return;
        QScopedValueRollback lock(editing,true);
        auto rev=doc.revision();
        if(!doc.snapshot())return;
        action();
        if(doc.revision()!=rev)refresh();
    };
    auto *editingMenu=menuBar()->addMenu("编辑");
    auto *settings=menuBar()->addMenu("项目");
    auto *history=menuBar()->addMenu("排程");
    auto *viewMenu=menuBar()->addMenu("视图");
    auto *business=menuBar()->addMenu("业务管理");
    auto *tools=menuBar()->addMenu("工具");
    for(int i=0;i<tabs->count();++i)
        viewMenu->addAction(tabs->tabText(i),this,[this,i]{tabs->setCurrentIndex(i);});
    viewMenu->addSeparator();
    taskBar->setWindowTitle("任务工具栏");
    resourceBar->setWindowTitle("资源工具栏");
    viewMenu->addAction(taskBar->toggleViewAction());
    viewMenu->addAction(resourceBar->toggleViewAction());
    auto *advanced=tools->addMenu("高级工程记录");
    advanced->addAction("查看工程记录",this,[this]{showPage(records);});
    auto sourceCommand=[this](QMenu *menu,QString title,QString key){
        return menu->addAction(title,this,[this,key]{
            showPage(source);
            source->findChild<QPushButton *>(key)->click();
        });
    };
    validateDraft=sourceCommand(tools,"PFL 校验","sourceValidate");
    validateDraft->setObjectName("validateDraft");
    sourceCommand(tools,"格式化 PFL","sourceFormat");
    auto *library=tools->addMenu("公共工序库");
    for(bool create:{false,true})library->addAction(create?"新建公共库":"打开公共库",this,[=,this]{
        run([=,this]{libraryDialog(this,doc,create);});
    });
    settings->addAction("项目基本信息",this,[=,this]{run([this]{projectSettings(this,doc);});})->setObjectName("projectSettings");
    settings->addAction("项目日历",this,[=,this]{run([this]{calendarEditor(this,doc);});})->setObjectName("projectCalendar");
    auto group=[=,this](QMenu *menu,QList<QPair<QString,QString>> items){
        for(auto [title,key]:items)menu->addAction(title,this,[=,this]{
            const bool siteWorkspace=key=="SITE" || key=="PATH_NODES" || key=="ROUTES" || key=="ROUTE_STEPS" ||
                key=="SPACE_STATE" || key=="SPACE_CONDITIONS" || key=="SPACE_EFFECTS";
            QString target;
            if(key=="PROCESSES" || key=="PROCESS_LINKS" || key=="WORK_STEPS" || key=="STEP_LINKS" || siteWorkspace){
                const bool site=siteWorkspace;
                run([&]{target=catalogWorkspace(this,doc,site,[this](int id,bool route){instantiateTemplate(id,route);},showSource,key=="SITE"?QString():key);});
            }else run([&]{target=manage(this,doc,key,{},0,showSource);});
            if(!target.isEmpty() && resolveDraft(true))for(auto *item:taskRows)if(item->text(0)==target){
                showPage(rows);
                rows->setCurrentItem(item);
                rows->scrollToItem(item);
                break;
            }
        })->setObjectName(key);
    };
    business->addAction("全部排程约束",this,[=,this]{run([this]{overview(this,doc);});})->setObjectName("constraints");
    group(settings,{{"工种管理","TRADES"}});
    group(business,{{"任务依赖关系","DEPENDENCIES"}});
    group(business->addMenu("工序模板"),{{"工序库","PROCESSES"},{"工序衔接","PROCESS_LINKS"},
        {"模板步骤","WORK_STEPS"},{"步骤关系","STEP_LINKS"}});
    group(business->addMenu("路径与空间"),{{"现场空间","SITE"},{"路径节点","PATH_NODES"},{"通行路段","PATH_SEGMENTS"},
        {"运输路线","ROUTES"},{"路线步骤","ROUTE_STEPS"},{"空间状态","SPACE_STATE"},
        {"空间前提","SPACE_CONDITIONS"},{"完成效果","SPACE_EFFECTS"}});
    auto *site=business->addMenu("现场");
    site->addAction("现场进度设置",this,[=,this]{run([this]{projectSettings(this,doc,SettingsPage::Progress);});});
    auto *production=site->addAction("工期与生产率",this,[this]{
        if(auto *item=rows->currentItem())editTask(item->data(0,Qt::UserRole).toInt(),{},"durationValue");
    });
    production->setObjectName("taskWorkload");
    group(site,{{"施工实绩台账","ACTUALS"},{"实际工作区间","ACTUAL_WORK"},{"资源需求","REQUIREMENTS"},
        {"实际占用","ACTUAL_OCCUPANCY"},{"材料库存","MATERIALS"},{"材料需求","MATERIAL_DEMANDS"},
        {"到货","DELIVERIES"},{"实际消耗","ACTUAL_CONSUMPTION"}});
    auto *preferences=editingMenu->addAction("应用偏好…",this,[this]{
        bool accepted=false;
        int minutes=QInputDialog::getInt(this,"应用偏好","单次计算运行时限（分钟，比较两侧共用，0 不限制）",
            SolverProcess::runtimeMinutes(),0,35791,1,&accepted);
        if(accepted)QSettings().setValue("solver/runtimeMinutes",minutes);
    });
    preferences->setMenuRole(QAction::PreferencesRole);
    auto *scheduleSettings=history->addAction("排程设置",this,[=,this]{
        run([this]{projectSettings(this,doc,SettingsPage::Schedule);});
    });
    history->addAction("方案比较…",this,[=,this]{run([this]{compareProject(this,doc,{},solver.options());});});
    history->addAction("历史浏览器",this,[=,this]{run([&]{browseHistory(this,doc,path,current);});});
    auto *archive=history->addAction("归档当前快照",this,[this]{
        if(!resolveDraft(true))return;
        auto before=context();
        if(!current)return;
        auto file=QFileDialog::getSaveFileName(this,"归档当前快照",path+".history.json","JSON (*.json)");
        if(!current || before!=context() || file.isEmpty() || QFileInfo(file)==QFileInfo(path))return;
        try{archiveResult(file,doc.bytes(),*current,path);}
        catch(const std::exception &e){QMessageBox::warning(this,"归档失败",QString::fromUtf8(e.what()));}
    });

    history->addAction("查看只读归档",this,[this]{
        auto file=QFileDialog::getOpenFileName(this,"查看只读归档",{},"JSON (*.json)");
        if(file.isEmpty())return;
        try{viewArchive(this,file);}
        catch(const std::exception &e){QMessageBox::warning(this,"读取失败",QString::fromUtf8(e.what()));}
    });
    auto *help=menuBar()->addMenu("帮助");
    help->addAction("快速入门",this,[this]{
        QMessageBox::information(this,"PFL 工程",
            "先打开或新建工程。在项目菜单设置日历，在施工资源页维护资源，在业务管理中查看约束，双击任务或资源编辑。\n\n"
            "任务属性按分类页签组织；跨分类修改保存时合并为一次事务，可一次撤销。作业面/前后置/材料需求/施工实绩可从任务对象直接进入。"
            "“定位来源规则”仅供查看。结束任务编辑后可在工序库修改规则。材料库存可查询计划与实耗，双击返回任务。等待/养护使用自然连续时间，工日=480 分钟、自然日=1440 分钟。\n\n"
            "日期示例 2026-10-01，时刻示例 2026-10-01T08:30:15。班次用英文逗号分隔。"
            "项目日历优先于资源出勤设置。\n\n"
            "自动排程只更新内存结果。Ctrl+S 保存工程，将当前排程设为计划基线会写入 PFL。数据日期（实绩截止日）在业务管理 → 现场设置。"
            "排程菜单中的结果与当前路径及输入绑定，历史浏览器可归档输入快照。\n\n"
            "切换图表后用滚轮缩放，中键拖动。控制链表示本次排程的控制原因。");
    })->setShortcut(QKeySequence::HelpContents);
    help->addAction("语言规范",this,[this]{source->showHelp();});
    help->addAction("示例",this,[this]{source->showHelp(true);});
    help->addAction("关于 Planforge",this,[this]{
        QMessageBox::about(this,"关于 Planforge","Planforge · PFL 施工计划与排程");
    })->setMenuRole(QAction::AboutRole);
    auto *projectBar=addToolBar("工程");
    projectBar->setMovable(false);
    projectBar->setIconSize(QSize(16,16));
    auto tool=[this](QToolBar *bar,QString key,QString icon){
        auto *action=findChild<QAction *>(key);
        action->setIcon(actionIcon(icon));
        bar->addAction(action);
    };
    auto *createFile=files->addAction("新建",this,[this]{choose(true);});
    createFile->setShortcut(QKeySequence::New);
    auto *openFile=files->addAction("打开",this,[this]{choose(false);});
    openFile->setShortcut(QKeySequence::Open);
    auto *external=files->addAction("检查外部修改…",this,[this]{if(!editing)externalChange();});
    auto *save=files->addAction("保存",this,[this]{
        if(!path.isEmpty() && applyDraft() && ok(doc.save())){
            watch();
            title();
        }
    });
    save->setShortcut(QKeySequence::Save);
    source->changed=[this,save]{
        if(updateHistory)updateHistory();
        validateDraft->setEnabled(source->findChild<QPushButton *>("sourceValidate")->isEnabled());
        title();
        if(!source->dirty() && pending==context() && !replan.isActive())replan.start();
        save->setText(source->dirty()?"应用并保存":"保存");
    };
    auto *saveAs=files->addAction("另存为",this,[this]{saveCopy();});
    saveAs->setShortcut(QKeySequence::SaveAs);
    auto *menu=new QMenu(this);
    menu->setTitle("最近");
    files->insertMenu(save,menu);
    files->addAction(external);
    files->addAction("退出",this,&QWidget::close)->setShortcut(QKeySequence::Quit);
    projectBar->addActions({createFile,openFile,save});
    projectActions={save,saveAs,external};
    connect(menu,&QMenu::aboutToShow,this,[this,menu]{
        menu->clear();
        for(const auto &file:QSettings().value("recentPfl").toStringList())
            menu->addAction(file,this,[this,file]{if(leave())load(file,false);});
    });
    finishCard->setObjectName("projectFinish");

    auto *editor=source->findChild<QPlainTextEdit *>("pflSource");
    auto *undo=projectBar->addAction("撤销");
    auto *redo=projectBar->addAction("重做");
    undo->setObjectName("projectUndo");
    redo->setObjectName("projectRedo");
    undo->setToolTip("撤销工程操作");
    redo->setToolTip("重做工程操作");
    auto *menuUndo=new QAction(this);
    auto *menuRedo=new QAction(this);
    menuUndo->setObjectName("menuUndo");
    menuRedo->setObjectName("menuRedo");
    menuUndo->setShortcuts(QKeySequence::Undo);
    menuRedo->setShortcuts(QKeySequence::Redo);
    editingMenu->insertActions(preferences,{menuUndo,menuRedo});
    auto local=[this]{return currentPageContent()==source && source->localSession();};
    updateHistory=[=,this]{
        undo->setEnabled(doc.undoDepth()>0);
        redo->setEnabled(doc.canRedo());
        menuUndo->setText(local()?"撤销源码编辑":"撤销工程操作");
        menuRedo->setText(local()?"重做源码编辑":"重做工程操作");
        menuUndo->setEnabled(local()?editor->document()->isUndoAvailable():undo->isEnabled());
        menuRedo->setEnabled(local()?editor->document()->isRedoAvailable():redo->isEnabled());
    };
    connect(editor,&QPlainTextEdit::undoAvailable,this,updateHistory);
    connect(editor,&QPlainTextEdit::redoAvailable,this,updateHistory);
    for(bool back:{true,false}){
        auto *project=back?undo:redo;
        connect(project,&QAction::triggered,this,[this,back]{
            if(editing || (back?!doc.undoDepth():!doc.canRedo()))return;
            auto result=guardDraft(back?"应用并继续将立即撤销刚应用的源码事务。":"应用新事务将清除工程重做分支。");
            if(result==Guard::Cancel || (!back && result==Guard::Applied))return;
            if(source->localSession())source->sync(true);
            source->history(back);
        });
        connect(back?menuUndo:menuRedo,&QAction::triggered,this,[=]{
            if(!local())project->trigger();
            else if(back)editor->undo();
            else editor->redo();
        });
    }
    auto *bar=taskBar;
    depth->setRange(0,100);
    depth->setObjectName("taskDepth");
    depth->setSpecialValueText("全部层级");
    depth->setPrefix("层级 ");
    bar->addWidget(depth);
    bar->addAction("重新应用当前层级",this,[this]{applyDepth();})->setObjectName("applyDepth");
    connect(depth,&QSpinBox::valueChanged,this,[this]{applyDepth();});
    bar->addAction(actionIcon("expand"),"展开",this,[this]{depth->setValue(0);applyDepth();});
    bar->addAction(actionIcon("collapse"),"收起",this,[this]{depth->setValue(1);applyDepth();});
    auto *search=new QLineEdit;
    search->setObjectName("taskSearch");
    search->setMaximumWidth(320);
    search->setPlaceholderText("任务名称 · 回车定位");
    bar->insertWidget(bar->actions().first(),search);
    auto *find=editingMenu->addAction("查找",this,[=,this]{
        if(currentPageContent()==source){source->findChild<QPushButton *>("sourceSearch")->click();return;}
        auto *field=search;
        if(currentPageContent()==resourcesView){
            resourceBar->show();
            field=resourceBar->findChild<QLineEdit *>("resourceSearch");
        }
        else if(currentPageContent()==timePage)field=timelineFilter;
        else {showPage(rows);taskBar->show();}
        if(!field->isVisible()){
            bool accepted=false;
            auto query=QInputDialog::getText(this,"查找",field->placeholderText(),QLineEdit::Normal,field->text(),&accepted);
            if(accepted){field->setText(query);field->returnPressed();}
        }else{field->setFocus();field->selectAll();}
    });
    editingMenu->insertAction(preferences,find);
    projectActions<<find;
    auto findShortcut=[this,find]{
        find->setShortcut(currentPageContent()==source?QKeySequence():QKeySequence(QKeySequence::Find));
    };
    connect(tabs,&QTabWidget::currentChanged,this,findShortcut);
    findShortcut();
    connect(search,&QLineEdit::returnPressed,this,[=,this]{
        auto hits=rows->findItems(search->text(),Qt::MatchContains|Qt::MatchRecursive,1);
        if(!hits.isEmpty()){
            showPage(rows);
            auto *hit=hits[(hits.indexOf(rows->currentItem())+1)%hits.size()];
            for(auto *ancestor=hit->parent();ancestor;ancestor=ancestor->parent())ancestor->setExpanded(true);
            rows->setCurrentItem(hit);
            rows->scrollToItem(rows->currentItem());
        }
    });
    auto *sibling=bar->addAction(actionIcon("task_add"),"新增同级任务",this,[this]{
        auto *item=rows->currentItem();
        if(item && item->parent())editTask(0,item->parent()->data(0,Qt::UserRole).toInt());
        else editTask();
    });
    auto *child=bar->addAction(actionIcon("subtask_add"),"新增子任务",this,[this]{
        if(auto *item=rows->currentItem())editTask(0,item->data(0,Qt::UserRole).toInt());
    });
    auto *remove=bar->addAction(actionIcon("delete"),"删除任务及其子任务",this,[this]{
        if(currentPageContent()!=rows || !rows->currentItem())return;
        auto key=rows->currentItem()->data(0,Qt::UserRole);
        if(!resolveDraft(true) || currentPageContent()!=rows || !rows->currentItem() || rows->currentItem()->data(0,Qt::UserRole)!=key)return;
        auto before=context();
        auto recordsToRemove=doc.subtreeRecords(rows->currentItem()->data(0,Qt::UserRole).toInt());
        QVector<text::ProjectDocument::Change> changes;
        QMap<QString,int> counts;
        for(auto r:recordsToRemove){
            ++counts[r.at.section];
            changes.append(text::ProjectDocument::Change{r,{}});
        }
        QStringList preview;
        for(auto [section,count]:counts.asKeyValueRange())preview<<section+" × "+QString::number(count);
        if(QMessageBox::warning(this,"删除任务及关联记录",rows->currentItem()->text(1)+"\n"+preview.join("\n"),
                QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Yes &&
                before==context() && currentPageContent()==rows && rows->currentItem() &&
                rows->currentItem()->data(0,Qt::UserRole)==key && ok(doc.applyChanges(before.revision,changes,"删除任务子树")))refresh();
    });
    rows->moveRequested=[this](int id,auto parent,auto before){
        if(!resolveDraft(true))return;
        auto rev=doc.revision();
        if(ok(doc.moveTask(id,parent,before)) && doc.revision()!=rev)refresh();
    };
    auto *edit=bar->addAction("编辑任务",this,[this]{
        auto *item=rows->currentItem();
        if(item && item->data(0,Qt::UserRole).isValid())editTask(item->data(0,Qt::UserRole).toInt());
    });
    bar->insertActions(bar->actions().first(),{sibling,child,edit,remove});
    setupResources(resourceBar);

    automatic=projectBar->addAction("自动排程");
    automatic->setCheckable(true);

    replan.setSingleShot(true);
    replan.setInterval(300);
    connect(&replan,&QTimer::timeout,this,[this]{
        if(!automatic->isChecked() || pending!=context()){setPending(false);return;}
        if(source->dirty()){state->setText("自动排程等待草稿处理");return;}
        if(QApplication::activeModalWidget()){replan.start();return;}
        solve();
    });
    connect(automatic,&QAction::toggled,this,[this](bool on){
        if(!path.isEmpty())QSettings().setValue(preferenceKey()+"autoPlan",on);
        setPending(on && !current && !cancelAction->isEnabled());
    });
    cancelAction=projectBar->addAction("取消排程",this,[this]{solver.cancel();setPending(false);cancelAction->setEnabled(false);state->setText(current?"已取消 · 保留有效方案":"已取消");});
    connect(cancelAction,&QAction::changed,busy,[this,busy]{busy->setVisible(cancelAction->isEnabled());});
    cancelAction->setEnabled(false);
    approveAction=history->addAction("将当前排程设为计划基线",this,[this]{if(resolveDraft(true) && current && ok(doc.approve(*current)))refresh();});
    approveAction->setToolTip("将当前排程写入 PFL 的 PREVIOUS_PLAN，可撤销");
    approveAction->setStatusTip("将当前排程写入 PFL 的 PREVIOUS_PLAN，可撤销");
    history->insertAction(history->actions()[1],approveAction);
    auto *stretch=new QWidget;
    stretch->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    projectBar->insertWidget(automatic,stretch);
    auto *solveAction=projectBar->addAction(actionIcon("hammer","#ffffff"),"计算排程",this,[this]{
        QScopedValueRollback manual(manualSolve,true);
        if(resolveDraft())solve();
    });
    projectBar->insertAction(automatic,solveAction);
    auto *button=qobject_cast<QToolButton *>(projectBar->widgetForAction(solveAction));
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    history->insertActions(scheduleSettings,{solveAction,automatic,cancelAction});
    button->setAccessibleName(solveAction->text());
    button->setObjectName("primary");
    projectBar->addWidget(finishCard);
    tool(taskBar,"DEPENDENCIES","relations");
    tool(taskBar,"constraints","overview");
    auto *organize=new QMenu("施工组织",bar);
    bar->addAction(organize->menuAction());
    qobject_cast<QToolButton *>(bar->widgetForAction(organize->menuAction()))->setPopupMode(QToolButton::InstantPopup);
    auto *split=organize->addAction(actionIcon("split"),"按作业面拆分",this,[=,this]{
        if(currentPageContent()!=rows || !rows->currentItem())return;
        auto id=rows->currentItem()->data(0,Qt::UserRole).toInt();
        run([this,id]{if(currentPageContent()==rows && rows->currentItem()==taskRows.value(id))splitFaces(this,doc,id);},true);
    });
    auto *flow=organize->addAction("作业面流水",this,[=,this]{
        if(currentPageContent()!=rows || !rows->currentItem())return;
        auto id=rows->currentItem()->data(0,Qt::UserRole).toInt();
        run([this,id]{if(currentPageContent()==rows && rows->currentItem()==taskRows.value(id))flowFaces(this,doc,id);},true);
    });
    auto *generate=organize->addAction(actionIcon("template_add"),"从工序或路线生成任务",this,[=,this]{
        if(currentPageContent()!=rows || !resolveDraft() || currentPageContent()!=rows)return;
        auto input=doc.snapshot();
        if(!input)return;
        QMap<QString,QPair<int,bool>> choices;
        for(const auto &p:input->catalog.processes)choices[QString("作业 %1 %2").arg(p.id).arg(p.name)]={p.id,false};
        for(const auto &r:input->catalog.routes)choices[QString("路线 %1 %2").arg(r.id).arg(r.name)]={r.id,true};
        if(choices.empty()){QMessageBox::information(this,"从工序或路线生成任务","请先在业务管理的工序模板或路径与空间中定义作业或路线");return;}
        auto before=context();
        auto selected=QInputDialog::getItem(this,"从工序或路线生成任务","模板",choices.keys(),0,false);
        if(selected.isEmpty() || before!=context())return;
        auto [id,route]=choices[selected];
        run([&]{instantiateTemplate(id,route);});
    });
    advanced->addAction("新增记录",this,[this]{editRecord(-1);});
    auto *deleteRecord=advanced->addAction("删除记录",this,[this]{
        if(!resolveDraft(true))return;
        auto before=context();
        auto index=records->indexOfTopLevelItem(records->currentItem());
        if(currentPageContent()==records && index>=0 &&
            QMessageBox::question(this,"删除记录","确认删除当前记录？")==QMessageBox::Yes &&
            before==context() && ok(doc.removeRecord(index)))refresh();
    });
    connect(records,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem *item){
        editRecord(records->indexOfTopLevelItem(item));
    });
    saveResult=history->addAction("保存结果",this,[this]{if(resolveDraft(true))resultDialog(true);});
    history->addAction("打开结果",this,[this]{if(resolveDraft())resultDialog(false);});
    exportAction=new QAction(actionIcon("export"),"导出 PNG",this);
    connect(exportAction,&QAction::triggered,this,[this]{
        if(!resolveDraft(true) || !current)return;
        auto before=context();
        auto file=QFileDialog::getSaveFileName(this,"导出图表","排程.png","PNG (*.png)");
        if(before!=context() || file.isEmpty() || !current || QFileInfo(file)==QFileInfo(path))return;
        try{
            auto *page=currentPageContent();
            chartPages.ensure(page==single || page==network?page:gantt);
            if(page==single)single->exportFullImage(file);
            else if(page==network)network->exportFullImage(file);
            else gantt->exportFullImage(file);
        }catch(const std::exception &e){QMessageBox::warning(this,"导出失败",QString::fromUtf8(e.what()));}
    });
    connect(rows,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem *item,int column){
        if(currentPageContent()==rows && item->data(0,Qt::UserRole).isValid()){
            rows->setCurrentItem(item);
            QString focus="basic";
            if(column==2)focus="duration";
            else if(column==12)focus="actuals";
            else if(column==14)focus="spatial";
            else if(column==15)focus="resources";
            else if(column==10)focus="resources";
            editTask(item->data(0,Qt::UserRole).toInt(),{},focus);
            return;
        }
    });
    auto recordState=[this,deleteRecord]{deleteRecord->setEnabled(currentPageContent()==records && records->currentItem());};
    connect(records,&QTreeWidget::currentItemChanged,this,recordState);
    connect(tabs,&QTabWidget::currentChanged,this,recordState);
    recordState();
    for(auto *menu:{settings,business,tools,history})for(auto *a:menu->actions())
        if(a!=validateDraft && a!=cancelAction && a!=approveAction && a!=saveResult && a!=archive && a->text()!="查看只读归档")
            projectActions<<a;
    auto organizationState=[sibling,organize,generate]{
        organize->menuAction()->setEnabled(sibling->isEnabled());
        generate->setEnabled(sibling->isEnabled());
    };
    connect(sibling,&QAction::changed,this,organizationState);
    organizationState();
    for(auto *menu:{site,advanced,library})for(auto *a:menu->actions())
        if(a!=deleteRecord && a!=production)projectActions<<a;
    archive->setEnabled(false);
    connect(saveResult,&QAction::changed,archive,[this,archive]{archive->setEnabled(saveResult->isEnabled());});
    setupTaskMenu(edit,sibling,child,remove,production,split,flow);
    connect(tabs,&QTabWidget::currentChanged,this,[this]{
        chartPages.ensure(currentPageContent());
        updateActions();
    });
    for(auto *chart:QList<ChartView *>{gantt,network,single}){
        auto *controls=chartBars.value(chart);
        chartPreferences.append(chartControls(controls,chart));
        if(chart==gantt){
            tradeLegend->setObjectName("tradeLegend");
            tradeLegend->setMinimumWidth(50);
            tradeLegend->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
            controls->addWidget(tradeLegend);
        }else controls->addWidget(new QLabel(chart==single?"□ 活动　虚线为完成后开始　红框为控制活动":
            "○ 事件　箭线为工作　红色为控制链"));
        controls->addAction(exportAction);
    }
    updateActions();
    debounce.setSingleShot(true);
    debounce.setInterval(250);
    connect(&watcher,&QFileSystemWatcher::fileChanged,this,[this]{debounce.start();});
    connect(&watcher,&QFileSystemWatcher::directoryChanged,this,[this]{debounce.start();});
    connect(&debounce,&QTimer::timeout,this,[this]{externalChange();});
    resize(1250,750);
}
}
