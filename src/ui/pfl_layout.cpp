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
    tabs->addTab(resourcesView,"施工资源");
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
    source->navigate=[this,showSource](const text::Record &r){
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
                showPage(resourcesView);resourcesView->setCurrentItem(item);resourcesView->scrollToItem(item);return;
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
    connect(analysis,&QTreeWidget::itemActivated,this,[this](QTreeWidgetItem *item,int column){
        auto resource=item->data(3,Qt::UserRole).toString();
        if(column==3 && !resource.isEmpty()){
            auto found=resourcesView->findItems(resource,Qt::MatchExactly);
            if(!found.empty()){showPage(resourcesView);resourcesView->setCurrentItem(found.first());return;}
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
    auto *settings=menuBar()->addMenu("项目");
    settings->addAction("项目设置",this,[=,this]{run([this]{projectSettings(this,doc);});})->setObjectName("projectSettings");
    settings->addAction("项目日历",this,[=,this]{run([this]{calendarEditor(this,doc);});})->setObjectName("projectCalendar");
    auto group=[=,this](QMenu *menu,QList<QPair<QString,QString>> items){
        for(auto [title,key]:items)menu->addAction(title,this,[=,this]{
            if(key=="PROCESSES" || key=="SITE"){
                QString target;
                run([&]{target=catalogWorkspace(this,doc,key=="SITE",[this](int id,bool route){instantiateTemplate(id,route);},showSource);});
                if(!target.isEmpty())for(auto *item:taskRows)if(item->text(0)==target){
                    showPage(rows);
                    rows->setCurrentItem(item);
                    rows->scrollToItem(item);
                    break;
                }
            }else run([=,this]{manage(this,doc,key,{},0,showSource);});
        })->setObjectName(key);
    };
    settings->addAction("约束总览",this,[=,this]{run([this]{overview(this,doc);});})->setObjectName("constraints");
    group(settings,{{"工种与颜色","TRADES"},{"施工资源","RESOURCES"},{"约束关系","DEPENDENCIES"}});
    group(menuBar()->addMenu("工序模板"),{{"工序库","PROCESSES"},{"工序衔接","PROCESS_LINKS"},
        {"模板步骤","WORK_STEPS"},{"步骤关系","STEP_LINKS"}});
    group(menuBar()->addMenu("路径与空间"),{{"现场空间","SITE"},{"路径节点","PATH_NODES"},{"通行路段","PATH_SEGMENTS"},
        {"运输路线","ROUTES"},{"路线步骤","ROUTE_STEPS"},{"空间状态","SPACE_STATE"},
        {"空间前提","SPACE_CONDITIONS"},{"完成效果","SPACE_EFFECTS"}});
    auto *site=menuBar()->addMenu("现场");
    auto *production=site->addAction("选中任务的工期与工作量…",this,[this]{
        if(auto *item=rows->currentItem())editTask(item->data(0,Qt::UserRole).toInt());
    });
    production->setObjectName("taskWorkload");
    production->setEnabled(false);
    connect(rows,&QTreeWidget::currentItemChanged,this,[production](QTreeWidgetItem *item){
        production->setEnabled(item && item->data(0,Qt::UserRole).isValid());
    });
    group(site,{{"施工实绩","ACTUALS"},{"实际工作区间","ACTUAL_WORK"},{"资源需求","REQUIREMENTS"},
        {"实际占用","ACTUAL_OCCUPANCY"},{"材料库存","MATERIALS"},{"材料需求","MATERIAL_DEMANDS"},
        {"到货","DELIVERIES"},{"实际消耗","ACTUAL_CONSUMPTION"}});
    settings->addAction("外部进程时限…",this,[this]{
        bool accepted=false;
        int minutes=QInputDialog::getInt(this,"应用偏好","排程、展示或比较的单次进程时限（分钟，比较两侧共用，0 不限制）",
            SolverProcess::runtimeMinutes(),0,35791,1,&accepted);
        if(accepted)QSettings().setValue("solver/runtimeMinutes",minutes);
    });
    auto *history=menuBar()->addMenu("结果历史");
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
    connect(history,&QMenu::aboutToShow,this,[this,archive]{archive->setEnabled(current.has_value());});
    history->addAction("查看只读归档",this,[this]{
        auto file=QFileDialog::getOpenFileName(this,"查看只读归档",{},"JSON (*.json)");
        if(file.isEmpty())return;
        try{viewArchive(this,file);}
        catch(const std::exception &e){QMessageBox::warning(this,"读取失败",QString::fromUtf8(e.what()));}
    });
    auto *help=menuBar()->addMenu("帮助");
    help->addAction("PFL 编辑与排程",this,[this]{
        QMessageBox::information(this,"PFL 工程",
            "先打开或新建工程。在项目菜单设置日历、资源和约束，双击任务或资源编辑。\n\n"
            "日期示例 2026-10-01，时刻示例 2026-10-01T08:30:15。班次用英文逗号分隔。"
            "项目日历优先于资源出勤设置。\n\n"
            "自动排程只更新内存结果。Ctrl+S 保存工程，设为基准才会写入计划基线。"
            "文件菜单中的结果与当前路径及输入绑定，结果历史菜单可归档输入快照。\n\n"
            "切换图表后用滚轮缩放，中键拖动。控制链表示本次排程的控制原因。");
    })->setShortcut(QKeySequence::HelpContents);
    auto *projectBar=addToolBar("工程");
    projectBar->setMovable(false);
    projectBar->setIconSize(QSize(16,16));
    auto tool=[this](QToolBar *bar,QString key,QString icon){
        auto *action=findChild<QAction *>(key);
        action->setIcon(actionIcon(icon));
        bar->addAction(action);
    };
    files->addAction("新建",this,[this]{choose(true);})->setShortcut(QKeySequence::New);
    files->addAction("打开",this,[this]{choose(false);})->setShortcut(QKeySequence::Open);
    files->addAction("检查外部修改…",this,[this]{if(!editing)externalChange();});
    auto *save=files->addAction("保存",this,[this]{
        if(!path.isEmpty() && applyDraft() && ok(doc.save())){
            watch();
            title();
        }
    });
    save->setShortcut(QKeySequence::Save);
    source->changed=[this,save]{
        title();
        if(!source->dirty() && pending==context() && !replan.isActive())replan.start();
        save->setText(source->dirty()?"应用并保存":"保存");
    };
    files->addAction("另存为",this,[this]{saveCopy();})->setShortcut(QKeySequence::SaveAs);
    auto *menu=new QMenu(this);
    files->addAction("最近")->setMenu(menu);
    connect(menu,&QMenu::aboutToShow,this,[this,menu]{
        menu->clear();
        for(const auto &file:QSettings().value("recentPfl").toStringList())
            menu->addAction(file,this,[this,file]{if(leave())load(file,false);});
    });
    finishCard->setObjectName("projectFinish");

    auto projectHistory=[this](bool undo){
        if(!resolveDraft())return;
        if(source->localSession())source->sync(true);
        source->history(undo);
    };
    projectBar->addAction("撤销",this,[projectHistory]{projectHistory(true);})->setShortcut(QKeySequence::Undo);
    projectBar->addAction("重做",this,[projectHistory]{projectHistory(false);})->setShortcut(QKeySequence::Redo);
    auto *bar=taskBar;
    depth->setRange(0,100);
    depth->setObjectName("taskDepth");
    depth->setSpecialValueText("全部层级");
    depth->setPrefix("层级 ");
    bar->addWidget(depth);
    connect(depth,&QSpinBox::valueChanged,this,[this]{applyDepth();});
    bar->addAction(actionIcon("expand"),"展开",this,[this]{depth->setValue(0);applyDepth();});
    bar->addAction(actionIcon("collapse"),"收起",this,[this]{depth->setValue(1);applyDepth();});
    auto *search=new QLineEdit;
    search->setObjectName("taskSearch");
    search->setMaximumWidth(320);
    search->setPlaceholderText("任务名称 · 回车定位");
    bar->addWidget(search);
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
    bar->addAction(actionIcon("task_add"),"新增任务",this,[this]{
        auto *item=rows->currentItem();
        if(item && item->parent())editTask(0,item->parent()->data(0,Qt::UserRole).toInt());
        else editTask();
    });
    auto *child=bar->addAction(actionIcon("subtask_add"),"新增子项",this,[this]{
        if(auto *item=rows->currentItem())editTask(0,item->data(0,Qt::UserRole).toInt());
    });
    auto *remove=bar->addAction(actionIcon("delete"),"删除子树",this,[this]{
        if(!resolveDraft(true) || !rows->currentItem())return;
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
                before==context() && ok(doc.applyChanges(before.revision,changes,"删除任务子树")))refresh();
    });
    child->setEnabled(false);
    remove->setEnabled(false);
    rows->moveRequested=[this](int id,auto parent,auto before){
        if(!resolveDraft(true))return;
        auto rev=doc.revision();
        if(ok(doc.moveTask(id,parent,before)) && doc.revision()!=rev)refresh();
    };
    auto *edit=bar->addAction("编辑任务",this,[this]{
        auto *item=rows->currentItem();
        if(item && item->data(0,Qt::UserRole).isValid())editTask(item->data(0,Qt::UserRole).toInt());
    });
    edit->setEnabled(false);
    connect(rows,&QTreeWidget::currentItemChanged,this,[edit,child,remove](QTreeWidgetItem *item){
        child->setEnabled(item && item->text(0).startsWith('T'));
        remove->setEnabled(item!=nullptr);
        edit->setEnabled(item && item->data(0,Qt::UserRole).isValid());
    });
    bar->addAction("新增资源",this,[=,this]{run([this]{manage(this,doc,"RESOURCES","+");});});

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
    approveAction=projectBar->addAction("设为基准",this,[this]{if(resolveDraft(true) && current && ok(doc.approve(*current)))refresh();});
    auto *stretch=new QWidget;
    stretch->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    projectBar->addWidget(stretch);
    auto *solveAction=projectBar->addAction(actionIcon("hammer","#ffffff"),"排程",this,[this]{
        QScopedValueRollback manual(manualSolve,true);
        if(resolveDraft())solve();
    });
    auto *button=qobject_cast<QToolButton *>(projectBar->widgetForAction(solveAction));
    button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    button->setAccessibleName(solveAction->text());
    button->setObjectName("primary");
    projectBar->addWidget(finishCard);
    tool(taskBar,"DEPENDENCIES","relations");
    tool(taskBar,"constraints","overview");
    auto *split=bar->addAction(actionIcon("split"),"按作业面拆分",this,[=,this]{
        run([this]{if(auto item=rows->currentItem())splitFaces(this,doc,item->data(0,Qt::UserRole).toInt());},true);
    });
    auto *flow=bar->addAction("作业面流水",this,[=,this]{
        run([this]{if(auto item=rows->currentItem())flowFaces(this,doc,item->data(0,Qt::UserRole).toInt());},true);
    });
    split->setEnabled(false);
    flow->setEnabled(false);
    connect(rows,&QTreeWidget::currentItemChanged,this,[split,flow](QTreeWidgetItem *item){
        split->setEnabled(item && item->text(0).startsWith('T'));
        flow->setEnabled(item && item->childCount());
    });
    bar->addAction(actionIcon("template_add"),"应用模板",this,[=,this]{
        if(!resolveDraft())return;
        auto input=doc.snapshot();
        if(!input)return;
        QMap<QString,QPair<int,bool>> choices;
        for(const auto &p:input->catalog.processes)choices[QString("作业 %1 %2").arg(p.id).arg(p.name)]={p.id,false};
        for(const auto &r:input->catalog.routes)choices[QString("路线 %1 %2").arg(r.id).arg(r.name)]={r.id,true};
        if(choices.empty()){QMessageBox::information(this,"应用模板","请先在工序模板或路径与空间菜单定义作业或路线");return;}
        auto before=context();
        auto selected=QInputDialog::getItem(this,"应用模板","模板",choices.keys(),0,false);
        if(selected.isEmpty() || before!=context())return;
        auto [id,route]=choices[selected];
        run([&]{instantiateTemplate(id,route);});
    });
    files->addAction("新增记录",this,[this]{editRecord(-1);});
    files->addAction("删除记录",this,[this]{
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
    saveResult=files->addAction("保存结果",this,[this]{if(resolveDraft(true))resultDialog(true);});
    files->addAction("打开结果",this,[this]{if(resolveDraft())resultDialog(false);});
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
    connect(rows,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem *item){
        if(item->data(0,Qt::UserRole).isValid()){
            editTask(item->data(0,Qt::UserRole).toInt());
            return;
        }
    });
    connect(resourcesView,&QTreeWidget::itemDoubleClicked,this,[=,this](QTreeWidgetItem *item){
        run([this,key=item->text(0)]{manage(this,doc,"RESOURCES",key);},true);
    });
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
