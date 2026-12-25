#include "pfl_compare_dialog.h"
#include "pfl_window_p.h"
#include "pfl_forms.h"
#include "pfl_tools.h"
#include "pfl_history.h"
#include "pfl_charts.h"
#include "pfl_display.h"
#include "appearance.h"
#include "icons.h"
#include "pfl_form_p.h"
#include <QMenuBar>
#include <QTabBar>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QProgressBar>
#include <QToolButton>
#include <QSplitter>
#include "form_layout.h"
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
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QTimer>
#include <QDialog>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPainter>

namespace {
class WorkspaceRule final : public QWidget {
public:
    explicit WorkspaceRule(QWidget *parent) : QWidget(parent) { setFixedHeight(28); }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const QColor ink("#514f44");
        p.fillRect(1,6,5,16,ink);
        p.fillRect(9,6,2,16,ink);
        auto type=font();
        type.setPixelSize(14);
        type.setLetterSpacing(QFont::AbsoluteSpacing,3);
        type.setWeight(QFont::DemiBold);
        p.setFont(type);
        p.setPen(ink);
        const QString title=QStringLiteral("PLANFORGE");
        p.drawText(20,19,title);
        const int start=32+p.fontMetrics().horizontalAdvance(title);
        p.fillRect(start,12,width()-start,1,ink);
        p.fillRect(start,16,width()-start,1,QColor("#928e7b"));
        for(int x=width()-10;x>start+10;x-=24){
            p.fillRect(x-2,10,5,5,ink);
            p.fillRect(x-1,16,3,3,ink);
        }
    }
};

QIcon workspaceMarker(){
    QIcon icon;
    for(auto state:{QIcon::Off,QIcon::On}){
        QPixmap mark(14,14);
        mark.fill(Qt::transparent);
        QPainter p(&mark);
        p.fillRect(4,4,10,10,QColor(58,56,47,64));
        p.fillRect(1,1,10,10,state==QIcon::On ? QColor("#e4e0cb") : QColor("#565448"));
        p.end();
        icon.addPixmap(mark,QIcon::Normal,state);
    }
    return icon;
}

// Keeps the full mode/preview text available to accessibility and tests while
// painting an elided string inside a fixed width. Otherwise long drag previews
// resize the toolbar on every tick and make the whole control strip jump.
class ElidingLabel final : public QLabel {
public:
    using QLabel::QLabel;
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setFont(font());
        painter.setPen(palette().color(QPalette::WindowText));
        const QRect area = contentsRect();
        const QString shown = fontMetrics().elidedText(text(), Qt::ElideRight, area.width());
        painter.drawText(area, int(alignment()) | Qt::TextSingleLine, shown);
    }
};
}

namespace pf::ui {
void PflWindow::instantiateTemplate(int id,bool route){
    auto input=doc.snapshot();
    if(!input)return;
    auto original=context();
    auto initial=route?input->catalog.routes[id].name:input->catalog.processes[id].name;
    QDialog options(this);
    options.setWindowTitle("实例参数");
    QFormLayout layout(&options);
    configurePlanforgeForm(layout);
    options.setMinimumWidth(560);
    QLineEdit label(initial);
    layout.addRow("实例名称",&label);
    QComboBox parent;
    parent.addItem("顶层",0);
    QSet<int> summaries;
    for(const auto &task:input->model.tasks)if(task.parentId)summaries.insert(*task.parentId);
    for(const auto &task:input->model.tasks)if(summaries.contains(task.id))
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
    if(bar)layout->addWidget(bar);
    layout->addWidget(content,1);
    return page;
}

void PflWindow::addRoute(const QString &page,const QString &subpage,QWidget *content){
    if(!page.isEmpty())subpages.insert(page+"/"+subpage,content);
    if(content)widgetRoutes.insert(content,{page,subpage});
}
void PflWindow::showPage(QWidget *content){
    if(!content)return;
    if(content==records){openAdvancedRecords();return;}
    auto route=widgetRoutes.value(content);
    if(route.first.isEmpty()){
        if(content==source)route={"source","editor"};
        else if(content==rows)route={"tasks","tree"};
        else if(content==resourcesView)route={"resources","crew"};
        else return;
    }
    navigate(route.first,route.second);
}

PflWindow::PflWindow(QString program,int watchdogMs):solver(program,watchdogMs){
    solver.solveStarted=[this]{emit scheduleStarted();};
    setWindowIcon(applicationIcon());
    setStyleSheet(pythonApplicationStyle());
    setContentsMargins(12,6,12,8);
    tabs->setObjectName("contentTabs");
    tabs->setDocumentMode(true);
    setWindowTitle("Planforge");
    auto *central=new QWidget(this);
    auto *centralLayout=new QVBoxLayout(central);
    centralLayout->setContentsMargins(0,0,0,0);
    centralLayout->setSpacing(0);
    temporaryBar=new QWidget(central);
    temporaryBar->setObjectName("temporaryViewBar");
    auto *temporaryLayout=new QHBoxLayout(temporaryBar);
    temporaryLayout->setContentsMargins(6,3,6,3);
    temporaryLabel=new QLabel(temporaryBar);
    temporaryLabel->setObjectName("temporaryViewLabel");
    temporaryLabel->setTextFormat(Qt::PlainText);
    temporaryReturnButton=new QToolButton(temporaryBar);
    temporaryReturnButton->setObjectName("temporaryViewReturn");
    temporaryReturnButton->setText("返回原视图");
    temporaryReturnButton->setToolTip("结束临时展开并返回之前的页面、对象和焦点，不写入长期偏好");
    connect(temporaryReturnButton,&QToolButton::clicked,this,[this]{endTemporaryView();});
    temporaryLayout->addWidget(temporaryLabel,1);
    temporaryLayout->addWidget(temporaryReturnButton);
    temporaryBar->setVisible(false);
    centralLayout->addWidget(temporaryBar);
    centralLayout->addWidget(new WorkspaceRule(central));
    tabs->tabBar()->setObjectName("workspaceTabs");
    tabs->setIconSize(QSize(14,14));
    centralLayout->addWidget(tabs,1);
    setCentralWidget(central);
    state->setObjectName("scheduleState");
    auto *busy=new QProgressBar;
    busy->setRange(0,0);
    busy->setFixedWidth(80);
    statusBar()->addPermanentWidget(busy);
    busy->hide();
    solver.progress=[this](QString label){state->setText(label);};
    statusBar()->addPermanentWidget(state);
    editingDepthStatusLabel=new QLabel(this);
    editingDepthStatusLabel->setObjectName("editingDepthStatus");
    editingDepthStatusLabel->setTextFormat(Qt::PlainText);
    editingDepthStatusLabel->setToolTip("切换只改变界面显示，已设置的条件仍参与排程。");
    statusBar()->addPermanentWidget(editingDepthStatusLabel);
    rows->setObjectName("taskTree");
    resourcesView->setObjectName("resourceTree");
    resourcesView->setHeaderLabels({"编号","名称","类别","容量","技能","启用","备注"});
    // Tile the paper grid through the view palette so item highlights cover it.
    QPixmap paper(12,12);
    paper.fill(QColor("#e3e0cd"));
    QPainter grid(&paper);
    grid.fillRect(0,0,1,12,QColor("#dedbc8"));
    grid.fillRect(0,0,12,1,QColor("#dedbc8"));
    grid.end();
    auto taskPalette=rows->palette();
    taskPalette.setBrush(QPalette::Base,QBrush(paper));
    rows->setPalette(taskPalette);
    rows->setAlternatingRowColors(true);
    rows->setUniformRowHeights(true);
    QStringList headers;
    for(const auto &def:taskColumnDefs())headers<<def.title;
    rows->setHeaderLabels(headers);
    rows->setColumnCount(taskColumnDefs().size());
    rows->setTreePosition(1);
    rows->header()->setSortIndicatorShown(false);
    rows->header()->setSectionsClickable(true);
    connect(rows->header(),&QHeaderView::sectionClicked,this,[this](int column){
        rows->sortItems(column,rows->header()->sortIndicatorOrder());
        rows->header()->setSortIndicatorShown(true);
    });
    rows->setExpandsOnDoubleClick(false);
    crewCalendar->setHeaderLabels({"班组","任务","开始","结束","来源"});
    crewCalendar->setSortingEnabled(true);
    for(int column:{1,2,3})crewCalendar->setColumnWidth(column,190);
    gantt->setObjectName("gantt");
    network->setObjectName("doubleArrow");
    single->setObjectName("singleNode");
    timeline->setObjectName("siteTimeline");
    timeline->setHeaderLabels({"时刻","事件或冲突","来源","资源 / 材料","任务","数量或阻塞详情"});
    timeline->setSortingEnabled(true);
    timeline->sortItems(0,Qt::AscendingOrder);
    for(int c:{0,1,2})timeline->setColumnWidth(c,190);
    timelineFilter->setObjectName("timelineFilter");
    timelineFilter->setPlaceholderText("查询事件、任务、材料或阻塞原因");
    connect(timelineFilter,&QLineEdit::textChanged,this,[this](const QString &needle){
        for(int i=0;i<timeline->topLevelItemCount();++i){
            auto *row=timeline->topLevelItem(i);
            QStringList fields;
            for(int c=0;c<row->columnCount();++c)fields<<row->text(c);
            row->setHidden(!fields.join(" ").contains(needle,Qt::CaseInsensitive));
        }
    });
    analysis->setObjectName("scheduleAnalysis");

    auto *taskBar=new QToolBar("任务",this);
    taskBar->setObjectName("taskBar");
    taskBar->setMovable(false);
    taskBar->setIconSize(QSize(16,16));
    auto *resourceBar=new QToolBar("施工资源",this);
    resourceBar->setObjectName("resourceBar");
    resourceBar->setMovable(false);
    resourceBar->setIconSize(QSize(16,16));

    auto *files=menuBar()->addMenu("文件");
    auto *editingMenu=menuBar()->addMenu("编辑");
    auto *settings=menuBar()->addMenu("项目");
    auto *history=menuBar()->addMenu("排程");
    auto *viewMenu=menuBar()->addMenu("视图");
    auto *tools=menuBar()->addMenu("工具");
    auto *help=menuBar()->addMenu("帮助");

    auto showSource=[this](text::Record r){
        source->sync();
        if(!source->locateRecord(r)){statusBar()->showMessage("尚未应用或无法唯一定位",5000);return;}
        navigate("source","editor");
    };
    auto run=[this](auto action,bool targeted=false){
        if(editing || !resolveDraft(targeted))return;
        QScopedValueRollback lock(editing,true);
        auto rev=doc.revision();
        if(!doc.snapshot())return;
        action();
        if(doc.revision()!=rev)refresh();
    };

    auto local=[this]{return activePage=="source" && source->localSession();};
    updateHistory=[this]{Q_UNUSED(this);};
    // Project toolbar and primary actions.
    auto *projectBar=addToolBar("工程");
    projectBar->setObjectName("projectBar");
    projectBar->setMovable(false);
    projectBar->setIconSize(QSize(16,16));
    auto tool=[this](QToolBar *bar,QString key,QString icon){
        auto *action=findChild<QAction *>(key);
        action->setIcon(actionIcon(icon));
        bar->addAction(action);
    };
    // File commands live only in the File menu; the toolbar keeps room for
    // workflow controls instead of duplicating New/Open/Save buttons.
    files->addAction("新建",this,[this]{choose(true);})->setShortcut(QKeySequence::New);
    files->addAction("打开",this,[this]{choose(false);})->setShortcut(QKeySequence::Open);
    auto *external=files->addAction("检查外部修改…",this,[this]{if(!editing)externalChange();});
    auto *save=files->addAction("保存",this,[this]{
        if(!path.isEmpty() && applyDraft() && ok(doc.save())){
            ++counters.saves;
            emit projectSaved(path);
            watch();
            title();
        }
    });
    save->setObjectName("saveProject");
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
    projectActions={save,saveAs,external};
    connect(menu,&QMenu::aboutToShow,this,[this,menu]{
        menu->clear();
        for(const auto &file:QSettings().value("recentPfl").toStringList())
            if(file.endsWith(".pfl",Qt::CaseInsensitive))
                menu->addAction(file,this,[this,file]{if(leave())load(file,false);});
    });
    finishCard->setObjectName("projectFinish");
    finishCard->setFixedWidth(310);
    finishCard->setAlignment(Qt::AlignCenter);

    auto *editor=source->findChild<QPlainTextEdit *>("pflSource");
    // Undo/redo are exposed by the Edit menu; keep the project-history actions
    // as hidden programmatic handles so toolbar and tests share one semantics.
    auto *undo=new QAction("撤销",this);
    auto *redo=new QAction("重做",this);
    undo->setObjectName("projectUndo");
    redo->setObjectName("projectRedo");
    undo->setToolTip("撤销上一工程事务");
    redo->setToolTip("重做工程事务");
    auto *menuUndo=new QAction(this);
    auto *menuRedo=new QAction(this);
    menuUndo->setObjectName("menuUndo");
    menuRedo->setObjectName("menuRedo");
    menuUndo->setShortcuts(QKeySequence::Undo);
    menuRedo->setShortcuts(QKeySequence::Redo);

    auto *preferences=editingMenu->addAction("应用偏好…",this,[this]{
        bool accepted=false;
        int minutes=QInputDialog::getInt(this,"应用偏好","单次计算运行时限（分钟，比较两侧共用，0 不限制）",
            SolverProcess::runtimeMinutes(),0,35791,1,&accepted);
        if(accepted)QSettings().setValue("solver/runtimeMinutes",minutes);
    });
    preferences->setMenuRole(QAction::PreferencesRole);
    editingMenu->insertActions(preferences,{menuUndo,menuRedo});
    updateHistory=[=,this]{
        undo->setEnabled(doc.undoDepth()>0);
        redo->setEnabled(doc.canRedo());
        menuUndo->setText(local()?"撤销源码编辑":"撤销工程操作");
        menuRedo->setText(local()?"重做源码编辑":"重做工程操作");
        menuUndo->setEnabled(local()?editor->document()->isUndoAvailable():undo->isEnabled());
        menuRedo->setEnabled(local()?editor->document()->isRedoAvailable():redo->isEnabled());
    };
    source->history=[this](bool undo){
        suppressTransactionCounter=true;
        const bool changed=undo?doc.undo():doc.redo();
        if(changed)refresh();
        suppressTransactionCounter=false;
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
            if(!source->localSession()){
                if(back){++counters.undoCommands;emit undoCommand();}
                else{++counters.redoCommands;emit redoCommand();}
            }
            source->history(back);
        });
        connect(back?menuUndo:menuRedo,&QAction::triggered,this,[=]{
            if(!local())project->trigger();
            else if(back)editor->undo();
            else editor->redo();
        });
    }

    // Task toolbar controls.
    auto *bar=taskBar;
    depth->setRange(0,100);
    depth->setObjectName("taskDepth");
    depth->setSpecialValueText("全部层级");
    depth->setPrefix("层级 ");
    depth->setToolTip("任务树展开层级，独立于编辑深度");
    auto *depthLabel=new QLabel("任务树层级",bar);
    depthLabel->setObjectName("taskDepthLabel");
    depthLabel->setToolTip("任务树展开层级，独立于编辑深度");
    bar->addWidget(depthLabel);
    bar->addWidget(depth);
    bar->addAction("重新应用当前层级",this,[this]{applyDepth();})->setObjectName("applyDepth");
    connect(depth,&QSpinBox::valueChanged,this,[this]{applyDepth();});
    bar->addAction(actionIcon("expand"),"展开",this,[this]{depth->setValue(0);applyDepth();});
    bar->addAction(actionIcon("collapse"),"收起",this,[this]{depth->setValue(1);applyDepth();});
    auto *search=new QLineEdit;
    search->setObjectName("taskSearch");
    search->setPlaceholderText("任务名称 · 回车定位");
    bar->insertWidget(bar->actions().first(),search);
    auto *columnsAction=bar->addAction("列设置…",this,[this]{
        if(configureTaskColumns(this,rows,preferenceKey())){
            applyTaskColumns(rows,loadTaskColumns(preferenceKey()));
            const auto features=editingDepth.features();
            for(const auto &def:taskColumnDefs())
                if(!columnVisible(def.logical,features))rows->header()->setSectionHidden(def.logical,true);
        }
    });
    columnsAction->setObjectName("taskColumns");
    auto *sibling=bar->addAction(actionIcon("task_add"),"新增同级任务",this,[this]{
        auto *item=rows->currentItem();
        if(item && item->parent())editTask(0,item->parent()->data(0,Qt::UserRole).toInt());
        else editTask();
    });
    sibling->setObjectName("addSiblingTask");
    auto *child=bar->addAction(actionIcon("subtask_add"),"新增子任务",this,[this]{
        if(auto *item=rows->currentItem())editTask(0,item->data(0,Qt::UserRole).toInt());
    });
    child->setObjectName("addChildTask");
    auto *remove=bar->addAction(actionIcon("delete"),"删除任务及其子任务",this,[this]{
        if(activePage!="tasks" || !rows->currentItem())return;
        auto key=rows->currentItem()->data(0,Qt::UserRole);
        if(!resolveDraft(true) || activePage!="tasks" || !rows->currentItem() || rows->currentItem()->data(0,Qt::UserRole)!=key)return;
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
                before==context() && activePage=="tasks" && rows->currentItem() &&
                rows->currentItem()->data(0,Qt::UserRole)==key && ok(doc.applyChanges(before.revision,changes,"删除任务子树")))refresh();
    });
    rows->moveRequested=[this](int id,auto parent,auto before){
        if(!resolveDraft(true))return;
        auto rev=doc.revision();
        if(ok(doc.moveTask(id,parent,before)) && doc.revision()!=rev){
            refresh();
            if(auto *moved=taskRows.value(id)){
                for(auto *ancestor=moved->parent();ancestor;ancestor=ancestor->parent())ancestor->setExpanded(true);
                rows->setCurrentItem(moved);
                rows->scrollToItem(moved);
            }
        }
    };
    auto *edit=bar->addAction("编辑任务",this,[this]{
        auto *item=rows->currentItem();
        if(item && item->data(0,Qt::UserRole).isValid())editTask(item->data(0,Qt::UserRole).toInt());
    });
    edit->setObjectName("editTaskAction");
    bar->insertActions(bar->actions().first(),{sibling,child,edit,remove});

    auto *relations=history->addMenu("任务关系");
    QAction *serialAction=nullptr,*unlinkSerialAction=nullptr;
    for(bool unlink:{false,true}){
        auto *action=relations->addAction(unlink?"取消串联":"按顺序串联",this,[this,run,unlink]{
            if(activePage!="tasks"){statusBar()->showMessage("请先切换到任务表",4000);return;}
            run([&]{
                QVector<int> visible;
                QTreeWidgetItemIterator it(rows,QTreeWidgetItemIterator::NotHidden);
                for(;*it;++it){
                    auto *ancestor=(*it)->parent();
                    while(ancestor && ancestor->isExpanded() && !ancestor->isHidden())ancestor=ancestor->parent();
                    if(!ancestor)visible<<(*it)->data(0,Qt::UserRole).toInt();
                }
                forms::orderedLinks(this,doc,visible,unlink);
            },true);
        });
        if(unlink){unlinkSerialAction=action;action->setObjectName("unlinkSerial");}
        else {serialAction=action;action->setObjectName("serialTasks");}
        bar->addAction(action);
    }
    QList<QAction *> parallelActions;
    for(bool reverse:{false,true}){
        auto *action=relations->addAction(reverse?"并行组 → 共同后继":"共同前置 → 并行组",this,[this,run,reverse]{
            run([&]{forms::batchLinks(this,doc,reverse);});
        });
        action->setObjectName(reverse?"parallelSuccessor":"parallelPredecessor");
        parallelActions<<action;
    }

    // Legacy/advanced record actions are kept under Tools for CRUD and source locating.
    auto *advancedRecords=tools->addMenu("高级工程记录");
    advancedRecords->addAction("查看工程记录",this,[this]{openAdvancedRecords();});
    auto *legacyBusiness=tools->addMenu("高级业务记录");
    auto *legacySite=legacyBusiness->addMenu("现场与资源");
    auto *legacyCatalog=legacyBusiness->addMenu("工序与空间");
    auto group=[this,run,showSource](QMenu *menu,QList<QPair<QString,QString>> items){
        for(auto [title,key]:items){
            auto *action=menu->addAction(title,this,[this,key,run,showSource,title]{
                const bool siteWorkspace=key=="SITE" || key=="PATH_NODES" || key=="ROUTES" || key=="ROUTE_STEPS" ||
                    key=="SPACE_STATE" || key=="SPACE_CONDITIONS" || key=="SPACE_EFFECTS";
                QString target;
                BusinessContext context;
                context.features=editingDepth.features();
                if(key=="PROCESSES" || key=="PROCESS_LINKS" || key=="WORK_STEPS" || key=="STEP_LINKS" || siteWorkspace){
                    const bool site=siteWorkspace;
                    if(site){
                        const auto resource=resourceBusinessContext(context.features.value(),{});
                        context.allowedResourceTypes=resource.allowedResourceTypes;
                        context.defaultResourceType=resource.defaultResourceType;
                        context.createResourceType=resource.createResourceType;
                    }
                    run([&]{target=catalogWorkspace(this,doc,site,[this](int id,bool route){instantiateTemplate(id,route);},showSource,key=="SITE"?QString():key,context);});
                }else run([&]{target=manage(this,doc,key,{},0,showSource,{},context);});
                if(!target.isEmpty() && resolveDraft(true)){
                    NavigationTarget nav;nav.kind=target.startsWith("EV")?"event":"task";nav.id=target;
                    navigateTo(nav);
                }
            });
            action->setObjectName(key);
            recordActions.insert(key,action);
        }
    };
    group(settings,{{"工种管理","TRADES"}});
    auto *overviewAction=legacyBusiness->addAction("全部排程约束",this,[this,run]{
        run([this]{
            BusinessContext context;context.features=editingDepth.features();
            overview(this,doc,context);
        });
    });
    overviewAction->setObjectName("CONSTRAINTS_OVERVIEW");
    recordActions.insert("CONSTRAINTS_OVERVIEW",overviewAction);
    group(legacyCatalog,{{"工序库","PROCESSES"},{"工序衔接","PROCESS_LINKS"},{"模板步骤","WORK_STEPS"},{"步骤关系","STEP_LINKS"},
        {"现场空间","SITE"},{"路径节点","PATH_NODES"},{"通行路段","PATH_SEGMENTS"},{"运输路线","ROUTES"},
        {"路线步骤","ROUTE_STEPS"},{"空间状态","SPACE_STATE"},{"空间前提","SPACE_CONDITIONS"},{"完成效果","SPACE_EFFECTS"}});
    legacySite->addAction("现场进度设置",this,[=,this]{run([this]{projectSettings(this,doc,SettingsPage::Progress);});})->setObjectName("siteProgressSettings");
    auto *production=legacySite->addAction("工期与生产率",this,[this]{
        if(auto *item=rows->currentItem())editTask(item->data(0,Qt::UserRole).toInt(),{},"durationValue");
    });
    production->setObjectName("taskWorkload");
    group(legacySite,{{"施工实绩台账","ACTUALS"},{"实际工作区间","ACTUAL_WORK"},{"资源需求","REQUIREMENTS"},
        {"实际占用","ACTUAL_OCCUPANCY"},{"材料库存","MATERIALS"},{"材料需求","MATERIAL_DEMANDS"},
        {"到货","DELIVERIES"},{"实际消耗","ACTUAL_CONSUMPTION"}});
    group(legacyBusiness,{{"任务依赖关系","DEPENDENCIES"}});

    settings->addAction("项目基本信息",this,[=,this]{run([this]{projectSettings(this,doc);});})->setObjectName("projectSettings");
    settings->addAction("项目日历",this,[this]{navigate("calendar","month");})->setObjectName("projectCalendar");
    auto *scheduleSettings=history->addAction("排程设置",this,[=,this]{
        run([this]{projectSettings(this,doc,SettingsPage::Schedule);});
    });
    scheduleSettings->setObjectName("scheduleSettings");
    history->addAction("方案比较…",this,[=,this]{run([this]{compareProject(this,doc,{},solver.options());});})->setObjectName("compareProjects");
    history->addAction("历史浏览器",this,[=,this]{run([this]{browseHistory(this,doc,path,current);});})->setObjectName("historyBrowser");
    auto *archive=history->addAction("归档当前快照",this,[this]{
        if(!resolveDraft(true))return;
        auto before=context();
        if(!current)return;
        auto file=QFileDialog::getSaveFileName(this,"归档当前快照",path+".history.json","JSON (*.json)");
        if(!current || before!=context() || file.isEmpty() || QFileInfo(file)==QFileInfo(path))return;
        try{archiveResult(file,doc.bytes(),*current,path);}
        catch(const std::exception &e){QMessageBox::warning(this,"归档失败",QString::fromUtf8(e.what()));}
    });
    archive->setObjectName("archiveSnapshot");
    auto *viewArchiveAction=history->addAction("查看只读归档",this,[this]{
        auto file=QFileDialog::getOpenFileName(this,"查看只读归档",{},"JSON (*.json)");
        if(file.isEmpty())return;
        try{viewArchive(this,file);}
        catch(const std::exception &e){QMessageBox::warning(this,"读取失败",QString::fromUtf8(e.what()));}
    });
    viewArchiveAction->setObjectName("viewArchive");

    auto *automatic=projectBar->addAction("自动排程");
    automatic->setCheckable(true);
    automatic->setObjectName("automaticSchedule");
    this->automatic=automatic;
    replan.setSingleShot(true);
    replan.setInterval(300);
    connect(&replan,&QTimer::timeout,this,[this,automatic]{
        if(!automatic->isChecked() || pending!=context()){setPending(false);return;}
        if(source->dirty()){state->setText("自动排程等待草稿处理");return;}
        if(QApplication::activeModalWidget()){replan.start();return;}
        solve();
    });
    connect(automatic,&QAction::toggled,this,[this](bool on){
        if(!path.isEmpty())QSettings().setValue(preferenceKey()+"autoPlan",on);
        setPending(on && !current && !cancelAction->isEnabled());
    });
    cancelAction=projectBar->addAction("取消排程",this,[this]{
        const auto st=solver.state();
        if(st==SolverProcess::State::Starting || st==SolverProcess::State::Running ||
           st==SolverProcess::State::Validating){
            ++counters.solveCancels;
            emit solveCancelled(false);
        }
        solver.cancel();setPending(false);cancelAction->setEnabled(false);state->setText(current?"已取消 · 保留有效方案":"已取消");});
    connect(cancelAction,&QAction::changed,busy,[this,busy]{busy->setVisible(cancelAction->isEnabled());});
    cancelAction->setEnabled(false);
    approveAction=history->addAction("将当前排程设为计划基线",this,[this]{if(resolveDraft(true) && current && ok(doc.approve(*current)))refresh();});
    approveAction->setToolTip("将当前排程写入 PFL 的 PREVIOUS_PLAN，可撤销");
    approveAction->setStatusTip("将当前排程写入 PFL 的 PREVIOUS_PLAN，可撤销");
    history->insertAction(history->actions()[1],approveAction);
    saveResult=history->addAction("保存结果",this,[this]{if(resolveDraft(true))resultDialog(true);});
    history->addAction("打开结果",this,[this]{if(resolveDraft())resultDialog(false);});
    exportAction=new QAction(actionIcon("export"),"导出 PNG",this);
    exportAction->setObjectName("exportPng");
    connect(exportAction,&QAction::triggered,this,[this]{
        if(!resolveDraft(true) || !current)return;
        auto before=context();
        auto file=QFileDialog::getSaveFileName(this,"导出图表","排程.png","PNG (*.png)");
        if(before!=context() || file.isEmpty() || !current || QFileInfo(file)==QFileInfo(path))return;
        try{
            QWidget *page=currentPageContent();
            if(activePage=="charts"){
                if(activeSubpage=="single"){chartPages.ensure(single);single->exportFullImage(file);}
                else if(activeSubpage=="dual"){chartPages.ensure(network);network->exportFullImage(file);}
                else {chartPages.ensure(gantt);gantt->exportFullImage(file);}
            }else (void)page;
        }catch(const std::exception &e){QMessageBox::warning(this,"导出失败",QString::fromUtf8(e.what()));}
    });
    auto *stretch=new QWidget;
    stretch->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    auto *stretchAction=projectBar->insertWidget(automatic,stretch);
    auto *solveAction=projectBar->addAction(actionIcon("hammer","#f4f1df"),"计算排程",this,[this]{
        QScopedValueRollback manual(manualSolve,true);
        if(resolveDraft())solve();
    });
    solveAction->setObjectName("solveSchedule");
    projectBar->insertAction(automatic,solveAction);
    auto *button=qobject_cast<QToolButton *>(projectBar->widgetForAction(solveAction));
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    history->insertActions(scheduleSettings,{solveAction,automatic,cancelAction,saveResult});
    button->setAccessibleName(solveAction->text());
    button->setObjectName("primary");
    projectBar->addWidget(finishCard);
    // Editing depth controls: six-tick slider, current mode label, independent custom button.
    editingDepthLabel=new QLabel("编辑深度",this);
    editingDepthLabel->setObjectName("editingDepthLabel");
    editingDepthSlider=new EditingDepthSlider(this);
    editingDepthSlider->setObjectName("editingDepthSlider");
    editingDepthCurrent=new ElidingLabel(this);
    editingDepthCurrent->setObjectName("editingDepthCurrent");
    editingDepthCurrent->setTextFormat(Qt::PlainText);
    editingDepthCurrent->setFixedWidth(200);
    editingDepthCurrent->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    editingDepthCurrent->setAlignment(Qt::AlignLeft|Qt::AlignVCenter);
    editingDepthCustomButton=new QToolButton(this);
    editingDepthCustomButton->setObjectName("editingDepthCustom");
    editingDepthCustomButton->setText("自定义…");
    editingDepthCustomButton->setToolTip("从当前预设复制功能集合，按模块调整并单独记忆。");
    editingDepthCustomButton->setAutoRaise(false);
    editingDepthCompactButton=new QToolButton(this);
    editingDepthCompactButton->setObjectName("editingDepthCompact");
    editingDepthCompactButton->setVisible(false);
    editingDepthCompactButton->setToolTip("打开六档编辑深度滑条和自定义操作");
    editingDepthPanel=new QWidget(this);
    editingDepthPanel->setObjectName("editingDepthPanel");
    auto *editingLayout=new QHBoxLayout(editingDepthPanel);
    editingLayout->setContentsMargins(6,0,2,0);
    editingLayout->setSpacing(4);
    editingLayout->addWidget(editingDepthLabel);
    editingLayout->addWidget(editingDepthSlider);
    editingLayout->addWidget(editingDepthCurrent);
    editingLayout->addWidget(editingDepthCustomButton);
    editingLayout->addWidget(editingDepthCompactButton);
    // Editing depth replaces the old file/undo buttons at the left of the
    // project toolbar; there is no separate second toolbar row anymore.
    projectBar->insertWidget(stretchAction,editingDepthPanel);
    connect(editingDepthSlider,&EditingDepthSlider::previewRequested,this,[this](int value){previewEditingDepth(value);});
    connect(editingDepthSlider,&EditingDepthSlider::commitRequested,this,[this](int value){commitEditingDepth(value);});
    connect(editingDepthSlider,&EditingDepthSlider::cancelRequested,this,[this]{cancelEditingDepthPreview();});
    connect(editingDepthCustomButton,&QToolButton::clicked,this,[this]{openEditingDepthCustomDialog();});
    connect(editingDepthCompactButton,&QToolButton::clicked,this,[this]{openEditingDepthCompactPopup();});
    tool(taskBar,"DEPENDENCIES","relations");
    tool(taskBar,"CONSTRAINTS_OVERVIEW","overview");
    for(auto *view:QList<QTreeWidget *>{rows,resourcesView}){
        view->setContextMenuPolicy(Qt::ActionsContextMenu);
        auto *locateSource=view->addAction("定位 PFL 源码",this,[this,view,showSource]{
            auto *item=view->currentItem();
            if(!item)return;
            const auto key=view==rows?item->text(0):item->data(0,Qt::UserRole).toString();
            for(const auto &r:doc.records()){
                if(view==resourcesView && r.at.section=="RESOURCES" && r.at.entity==key){showSource(r);return;}
                if(view==rows && (r.at.section=="TASKS"||r.at.section=="EVENTS") && r.at.entity==key){showSource(r);return;}
            }
            statusBar()->showMessage("由规则生成或无法唯一定位",5000);
        });
        locateSource->setObjectName("locateSource");
    }
    // Keep object names for existing automation. The dependency/overview actions open legacy dialogs.
    workfaceCapacityAction=new QAction("管理作业面容量",this);
    workfaceCapacityAction->setObjectName("manageWorkfaceCapacity");
    workfaceCapacityAction->setToolTip("按需打开作业面与通道容量管理，关闭后返回原任务，不改长期编辑深度");
    connect(workfaceCapacityAction,&QAction::triggered,this,[this]{openWorkfaceCapacityManager();});
    bar->addAction(workfaceCapacityAction);
    resourceBar->addAction(workfaceCapacityAction);
    auto *organize=new QMenu("施工组织",bar);
    organize->setObjectName("organizeMenu");
    bar->addAction(organize->menuAction());
    qobject_cast<QToolButton *>(bar->widgetForAction(organize->menuAction()))->setPopupMode(QToolButton::InstantPopup);
    QAction *refineAction=nullptr,*shareAction=nullptr;
    for(bool refine:{false,true}){
        auto *action=organize->addAction(refine?"细化普通任务":"共用设备或作业面",this,[this,run,refine]{
            if(activePage!="tasks" || !rows->currentItem())return;
            int id=rows->currentItem()->data(0,Qt::UserRole).toInt();
            run([this,id,refine]{
                if(activePage!="tasks" || rows->currentItem()!=taskRows.value(id))return;
                if(refine)forms::refineTask(this,doc,id,editingDepth.features());
                else forms::shareEquipment(this,doc,id,editingDepth.features());
            },true);
        });
        if(refine){refineAction=action;action->setObjectName("refineTask");}
        else {shareAction=action;action->setObjectName("shareEquipment");}
        rows->addAction(action);
    }
    auto *split=organize->addAction(actionIcon("split"),"按作业面拆分",this,[=,this]{
        if(activePage!="tasks" || !rows->currentItem())return;
        auto id=rows->currentItem()->data(0,Qt::UserRole).toInt();
        run([this,id]{if(activePage=="tasks" && rows->currentItem()==taskRows.value(id))splitFaces(this,doc,id);},true);
    });
    auto *flow=organize->addAction("作业面流水",this,[=,this]{
        if(activePage!="tasks" || !rows->currentItem())return;
        auto id=rows->currentItem()->data(0,Qt::UserRole).toInt();
        run([this,id]{if(activePage=="tasks" && rows->currentItem()==taskRows.value(id))flowFaces(this,doc,id);},true);
    });
    auto *generate=organize->addAction(actionIcon("template_add"),"从工序或路线生成任务",this,[=,this]{
        if(activePage!="tasks" || !resolveDraft() || activePage!="tasks")return;
        auto input=doc.snapshot();
        if(!input)return;
        QMap<QString,QPair<int,bool>> choices;
        const auto features=editingDepth.features();
        if(features.testFlag(Feature::ProcessLibrary))
            for(const auto &p:input->catalog.processes)choices[QString("作业 %1 %2").arg(p.id).arg(p.name)]={p.id,false};
        if(features.testFlag(Feature::TransportPath))
            for(const auto &r:input->catalog.routes)choices[QString("路线 %1 %2").arg(r.id).arg(r.name)]={r.id,true};
        if(choices.empty()){QMessageBox::information(this,"从工序或路线生成任务","请先在已开放的来源中定义工序或路线");return;}
        auto before=context();
        auto selected=QInputDialog::getItem(this,"从工序或路线生成任务","模板",choices.keys(),0,false);
        if(selected.isEmpty() || before!=context())return;
        auto [id,route]=choices[selected];
        run([&]{instantiateTemplate(id,route);});
    });
    split->setObjectName("splitFaces");
    flow->setObjectName("flowFaces");
    generate->setObjectName("generateFromTemplate");
    for(auto *action:{split,flow,generate})rows->addAction(action);
    // Business predicates are evaluated on every action refresh. They encode
    // actual task/page preconditions, never a blanket "project is loaded" rule.
    auto eligibleTaskCount=[this]{
        int count=0;
        for(int i=0;i<rows->topLevelItemCount();++i){
            QTreeWidgetItemIterator it(rows->topLevelItem(i));
            for(;*it;++it)if(!(*it)->isHidden() && (*it)->childCount()==0 && ((*it)->text(0).startsWith('T') || (*it)->text(0).startsWith("EV")))++count;
        }
        return count;
    };
    auto manualDependencyExists=[this]{
        for(const auto &r:doc.records())if(r.at.section=="DEPENDENCIES" && r.fields.value("source").value=="manual")return true;
        return false;
    };
    auto leafTaskSelected=[this]{
        if(activePage!="tasks")return false;
        auto *item=rows->currentItem();
        return item && item->text(0).startsWith('T') && item->childCount()==0;
    };
    auto taskSelected=[this]{
        if(activePage!="tasks")return false;
        auto *item=rows->currentItem();
        return item && item->text(0).startsWith('T');
    };
    auto allowedFeatureResourceExists=[this](Features allowed){
        const auto input=doc.snapshot();
        if(!input)return false;
        if(input->model.availableResources){
            for(const auto &res:*input->model.availableResources){
                if(res.type==ResourceType::Equipment && (allowed & Feature::Equipment)!=Feature::None)return true;
                if((res.servesAsWorkface()||res.type==ResourceType::Access) && (allowed & Feature::WorkfaceCapacity)!=Feature::None)return true;
            }
            return false;
        }
        for(const auto &r:input->model.tasks)for(const auto &res:r.resources){
            if(res.type==ResourceType::Equipment && (allowed & Feature::Equipment)!=Feature::None)return true;
            if((res.servesAsWorkface()||res.type==ResourceType::Access) && (allowed & Feature::WorkfaceCapacity)!=Feature::None)return true;
        }
        return false;
    };
    registerActionGate(serialAction,Feature::Dependencies,true,true);
    registerActionGate(unlinkSerialAction,Feature::Dependencies,true,true);
    setActionBusiness(serialAction,[eligibleTaskCount]{return eligibleTaskCount()>=2;});
    setActionBusiness(unlinkSerialAction,[eligibleTaskCount,manualDependencyExists]{return eligibleTaskCount()>=2 && manualDependencyExists();});
    for(auto *action:parallelActions){
        registerActionGate(action,Feature::Dependencies,true,true);
        setActionBusiness(action,[eligibleTaskCount]{return eligibleTaskCount()>=2;});
    }
    registerActionGate(refineAction,Feature::None,true,true);
    setActionBusiness(refineAction,[leafTaskSelected]{return leafTaskSelected();});
    registerActionGate(shareAction,Feature::Equipment|Feature::WorkfaceCapacity,true,true);
    setActionBusiness(shareAction,[this,leafTaskSelected,allowedFeatureResourceExists]{
        if(!leafTaskSelected())return false;
        // New equipment creation is possible whenever Equipment is open.
        return allowedFeatureResourceExists(Feature::Equipment|Feature::WorkfaceCapacity) ||
               (editingDepth.features() & Feature::Equipment)!=Feature::None;
    });
    registerActionGate(split,Feature::WorkfaceCapacity,true,true);
    setActionBusiness(split,[this,taskSelected]{
        return taskSelected() && resourcesView->property("explicitPool").toBool() &&
               !resourcesView->property("explicitPool").isNull();
    });
    registerActionGate(flow,Feature::WorkfaceCapacity,true,true);
    setActionBusiness(flow,[this]{
        auto *item=activePage=="tasks"?rows->currentItem():nullptr;
        return item && item->text(0).startsWith('T') && item->childCount()>0 &&
               resourcesView->property("explicitPool").toBool();
    });
    registerActionGate(generate,Feature::ProcessLibrary|Feature::TransportPath,true,true);
    setActionBusiness(generate,[this]{
        if(activePage!="tasks" || path.isEmpty())return false;
        const auto input=doc.snapshot();
        if(!input)return false;
        const auto features=editingDepth.features();
        const bool processes=(features & Feature::ProcessLibrary)!=Feature::None && !input->catalog.processes.isEmpty();
        const bool routes=(features & Feature::TransportPath)!=Feature::None && !input->catalog.routes.isEmpty();
        return processes || routes;
    });
    registerDerivedMenu(relations);
    registerDerivedMenu(organize);
    registerDerivedMenu(legacyCatalog);
    registerDerivedMenu(legacySite);

    setupResources(resourceBar);
    // Build the work areas.
    tasksPage=buildTasksWorkspace();
    tabs->addTab(tasksPage,"任务");
    outerPages.insert("tasks",tasksPage);
    addRoute("tasks","tree",rows);
    subpages.insert("tasks/tree",rows);
    // Points to the page wrapper for route display.
    subpagePages.insert("tasks/tree",tasksPage);

    chartsPage=buildChartsWorkspace();
    tabs->addTab(chartsPage,"进度图");
    outerPages.insert("charts",chartsPage);

    auto *calendarPage=buildCalendarWorkspace([this,run](QDate date){
        run([this,date]{projectSettings(this,doc,SettingsPage::Calendar,date);});
    });
    tabs->addTab(calendarPage,"日历");
    outerPages.insert("calendar",calendarPage);
    addRoute("calendar","month",calendarPage);

    resourcesPage=buildResourcesWorkspace();
    tabs->addTab(resourcesPage,"资源");
    outerPages.insert("resources",resourcesPage);

    catalogPage=buildCatalogWorkspace();
    tabs->addTab(catalogPage,"工序库");
    outerPages.insert("catalog",catalogPage);

    spacePage=buildSpaceWorkspace();
    tabs->addTab(spacePage,"空间与路径");
    outerPages.insert("space",spacePage);

    sitePage=buildSiteWorkspace();
    tabs->addTab(sitePage,"现场");
    outerPages.insert("site",sitePage);

    analysisPage=buildAnalysisWorkspace();
    tabs->addTab(analysisPage,"分析");
    outerPages.insert("analysis",analysisPage);

    sourcePage=buildSourceWorkspace();
    tabs->addTab(sourcePage,"PFL 源码");
    const auto marker=workspaceMarker();
    for(int i=0;i<tabs->count();++i)tabs->setTabIcon(i,marker);
    outerPages.insert("source",sourcePage);
    addRoute("source","editor",source);
    subpages.insert("source/editor",source);
    subpagePages.insert("source/editor",sourcePage);

    auto addView=[&](QMenu *menu,QString title,QString page,QString subpage){
        return menu->addAction(title,this,[this,page,subpage]{navigate(page,subpage);});
    };
    // View menu switches all work areas. Subpages remain reachable inside each work area.
    addView(viewMenu,"任务","tasks","tree")->setObjectName("view_tasks");
    addView(viewMenu,"进度图","charts","gantt")->setObjectName("view_charts");
    addView(viewMenu,"日历","calendar","month")->setObjectName("view_calendar");
    addView(viewMenu,"资源","resources","")->setObjectName("view_resources");
    addView(viewMenu,"工序库","catalog","")->setObjectName("view_catalog");
    addView(viewMenu,"空间与路径","space","")->setObjectName("view_space");
    addView(viewMenu,"现场","site","")->setObjectName("view_site");
    addView(viewMenu,"分析","analysis","report")->setObjectName("view_analysis");
    addView(viewMenu,"PFL 源码","source","editor")->setObjectName("view_source");
    auto *entitySelector=viewMenu->addAction("定位对象…",this,[this]{openEntitySelector();});
    entitySelector->setObjectName("openEntitySelector");
    entitySelector->setShortcut(QKeySequence("Ctrl+Shift+L"));
    entitySelector->setToolTip("按类型、编号或名称定位任务、事件、资源、材料、工序或空间");
    editingDepthMenu=viewMenu->addMenu("编辑深度");
    editingDepthMenu->setObjectName("editingDepthMenu");
    for(const auto &preset:editingDepthPresets()){
        auto *action=editingDepthMenu->addAction(editingDepthDisplayName(preset.depth),this,
            [this,value=preset.depth]{commitEditingDepth(int(value));});
        action->setCheckable(true);
        action->setObjectName(QString("editingDepthAction_%1").arg(preset.code));
        action->setToolTip(preset.summary+"\n切换只改变界面显示，已设置的条件仍参与排程。");
        editingDepthMenuActions.insert(int(preset.depth),action);
    }
    editingDepthMenu->addSeparator();
    auto *customDepthAction=editingDepthMenu->addAction("自定义…",this,[this]{openEditingDepthCustomDialog();});
    customDepthAction->setCheckable(true);
    customDepthAction->setObjectName("editingDepthActionCustom");
    editingDepthMenuActions.insert(-1,customDepthAction);
    auto *moreSettings=editingDepthMenu->addAction("更多设置…",this,[this]{openMissingModulesDialog();});
    moreSettings->setObjectName("editingDepthMore");
    viewMenu->setObjectName("viewMenu");
    auto *compatResources=new QAction("施工资源",this);
    compatResources->setObjectName("view_legacy_resources");
    connect(compatResources,&QAction::triggered,this,[this]{
        const auto features=editingDepth.features();
        if(features.testAnyFlags(Feature::Crew|Feature::Equipment|Feature::ResourceCalendar))
            navigate("resources","crew");
        else
            beginTemporaryView("resources","crew",Feature::Crew);
        if(auto *type=findChild<QComboBox *>("resourceCategory")){
            QSignalBlocker block(type);
            type->setCurrentIndex(0);
        }
        if(filterResources)filterResources();
        if(updateResourceActions)updateResourceActions();
    });
    addAction(compatResources);
    viewMenu->addSeparator();
    viewMenu->addAction(taskBar->toggleViewAction());
    viewMenu->addAction(resourceBar->toggleViewAction());
    taskBar->setWindowTitle("任务工具栏");
    resourceBar->setWindowTitle("资源工具栏");

    // Tools shortcuts for source validation/format and public library.
    auto sourceCommand=[this](QMenu *menu,QString title,QString key){
        return menu->addAction(title,this,[this,key]{
            navigate("source","editor");
            if(auto *b=source->findChild<QPushButton *>(key))b->click();
        });
    };
    validateDraft=sourceCommand(tools,"PFL 校验","sourceValidate");
    validateDraft->setObjectName("validateDraft");
    sourceCommand(tools,"格式化 PFL","sourceFormat");
    auto *library=tools->addMenu("公共工序库");
    for(bool create:{false,true})library->addAction(create?"新建公共库":"打开公共库",this,[=,this]{
        run([=,this]{libraryDialog(this,doc,create);});
    });

    // Global shortcuts.
    auto *find=editingMenu->addAction("查找",this,[=,this]{
        if(activePage=="source"){if(auto *b=source->findChild<QPushButton *>("sourceSearch"))b->click();return;}
        auto *field=search;
        if(activePage=="resources" && (activeSubpage=="crew" || activeSubpage=="equipment")){
            resourceBar->show();
            field=resourceBar->findChild<QLineEdit *>("resourceSearch");
        }
        else if(activePage=="site" && activeSubpage=="timeline")field=timelineFilter;
        else {navigate("tasks","tree");taskBar->show();}
        if(!field->isVisible()){
            bool accepted=false;
            auto query=QInputDialog::getText(this,"查找",field->placeholderText(),QLineEdit::Normal,field->text(),&accepted);
            if(accepted){field->setText(query);field->returnPressed();}
        }else{field->setFocus();field->selectAll();}
    });
    editingMenu->insertAction(preferences,find);
    projectActions<<find;
    auto findShortcut=[this,find]{
        find->setShortcut(activePage=="source"?QKeySequence():QKeySequence(QKeySequence::Find));
    };
    connect(tabs,&QTabWidget::currentChanged,this,findShortcut);
    findShortcut();
    connect(search,&QLineEdit::returnPressed,this,[=,this]{
        auto hits=rows->findItems(search->text(),Qt::MatchContains|Qt::MatchRecursive,1);
        if(!hits.isEmpty()){
            navigate("tasks","tree");
            auto *hit=hits[(hits.indexOf(rows->currentItem())+1)%hits.size()];
            for(auto *ancestor=hit->parent();ancestor;ancestor=ancestor->parent())ancestor->setExpanded(true);
            rows->setCurrentItem(hit);
            rows->scrollToItem(rows->currentItem());
        }
    });
    // Locate selected task in charts (three subpages).
    auto *locateGantt=rows->addAction("定位横道图",this,[this]{
        auto *item=rows->currentItem();
        if(activePage!="tasks" || !item || !current || !taskRows.contains(item->data(0,Qt::UserRole).toInt()))return;
        int id=item->data(0,Qt::UserRole).toInt();
        if(!locateTaskInChart(id,"gantt"))statusBar()->showMessage("当前横道图中无法定位该任务",5000);
    });
    auto *locateDual=rows->addAction("定位双代号网络图",this,[this]{
        auto *item=rows->currentItem();
        if(activePage!="tasks" || !item || !current || !taskRows.contains(item->data(0,Qt::UserRole).toInt()))return;
        int id=item->data(0,Qt::UserRole).toInt();
        if(!locateTaskInChart(id,"dual"))statusBar()->showMessage("当前双代号网络图中无法定位该任务",5000);
    });
    auto *locateSingle=rows->addAction("定位单代号网络图",this,[this]{
        auto *item=rows->currentItem();
        if(activePage!="tasks" || !item || !current || !taskRows.contains(item->data(0,Qt::UserRole).toInt()))return;
        int id=item->data(0,Qt::UserRole).toInt();
        if(!locateTaskInChart(id,"single"))statusBar()->showMessage("当前单代号网络图中无法定位该任务",5000);
    });
    locateGantt->setObjectName("locateGantt");
    locateDual->setObjectName("locateDual");
    locateSingle->setObjectName("locateSingle");

    help->addAction("快速入门",this,[this]{
        const auto defaults=defaultTaskColumns();
        QStringList names;
        for(const auto &key:defaults.order)if(defaults.visible.contains(key))names<<taskColumnByKey(key)->title;
        QMessageBox::information(this,"PFL 工程",
            "新建固定工期施工任务只需名称和工期，默认无需共享班组。旧 PFL 省略班组字段时施工和物流仍需共享班组。无依赖时允许并行；在排程 → 任务关系中串联、解除手工关系或建立并行组。\n\n"
            "并行组筛选不会取消已勾选任务，提交前请核对筛选外数量和全部关系。更换共同端点时会提示移除的选择。\n\n"
            "独立估算按每有效小时保存综合产量，工日按 8 小时换算。转固定默认采用当前估算，可恢复本次手填值。资源设置和日历独立提交，取消绑定仍保留。\n\n"
            "普通细化可按行填写名称、时长和单位，勾选资源后调整顺序。汇总修改只影响本项，均分工期或同步班组、设备需勾选并预览。\n\n"
            "应用任务修改或单独新增资源后，请查看“排程结果”。显示已过期时，请重新计算。任务摘要随当前勾选更新，新增设备后还需勾选才能绑定。\n\n"
            "先打开或新建工程。主窗口注册九个工作区：任务、进度图（横道图/双代号/单代号内部切换）、日历（L2 起显示）、资源（班组/设备/资源日历/工作区间/材料）、工序库、空间与路径、现场、分析（含只读结果历史）和 PFL 源码；高级工程记录在“工具 → 高级工程记录”。\n\n"
            "工具栏“编辑深度”六档滑条默认 L1 逻辑计划：L0 基础计划（任务、甘特图、基础分析）、L1 逻辑计划（前后置、网络图）、L2 时间计划（项目日历、时间条件）、L3 资源计划（资源、工序库、班组生产率、按需“管理作业面容量”）、L4 现场计划（空间与路径、现场材料与到货）、L5 动态计划（实际进度与实耗）。切换只改变普通界面入口的显示，不修改 PFL、不重置缩放或任务树展开；已设置的条件仍全部参与排程，隐藏字段保留原值。PFL 源码、诊断、控制链、历史只读证据、方案比较和已有结果解释在任何档位都可达；所有档位和自定义模式都显示完整工程的 PFL 源码标签页。主标签、菜单与回落使用同一路由，保留当前合法子页；定位隐藏对象时显示“临时展开 · 返回原视图”，只临时打开所需页面/字段，不写入偏好，返回后恢复原页、对象和焦点。滑条拖动只预览并按起点与目标列出新增/收起模块组，说明收起只隐藏入口、已设置条件仍生效；松开一次应用，Esc、失活、失去抓取或切换工程取消；悬停刻度显示用途与新增能力；“自定义…”可按模块勾选并单独记忆，隐藏动作按模块与业务前提门控。“更多设置…”列出缺失模块用途、起始预设，可“仅本次打开”临时展开或“切换至 Lx”一次切档，全部开放时显示空状态。任务表单顶部摘要区分已绑定、已定义未绑定与已设置，仅当前有效结果说明限制原因，无待排或冲突时显示“本次无待排或冲突”；摘要项可用鼠标或键盘定位，隐藏字段在原表单临时展开并聚焦，跨工作区保留草稿并返回原焦点，校验失败会显示并聚焦目标字段。\n\n"
            "任务表右侧“任务树层级”只控制任务树展开深度，与“编辑深度”相互独立。低档隐藏的高级字段仍保留在工程中，改任务名称不会影响它们。\n\n"
            "任务表默认显示"+names.join("、")+"。点击表头排序，编号按事件、任务分组后按数字排序。列设置可显示计划顺序，恢复默认会重置顺序、可见性和宽度。工期按工日（480 分钟）/自然日（1440 分钟）/小时/分钟显示；工程量模式读取领域公式，汇总、未记录和未计算不推断。\n\n"
            "任务属性按分类页签组织：“应用”提交到内存并保持窗口，“应用并关闭”成功后关闭，“取消”丢弃未应用修改，只有“保存”写盘；跨分类修改为一次事务、一次撤销。列表管理器逐项提交，关闭前提示已保留修改或未提交草稿。\n\n"
            "图表中双击唯一命中的任务打开属性；右键可定位任务树、打开属性、查看前后置、排程原因、关联资源或定位 PFL 源码；重叠节点不猜测。任务树右键可定位三种图表并保留缩放。“视图 → 定位对象…”（Ctrl+Shift+L）按类型和编号/名称统一定位对象。\n\n"
            "任务表右键可记录开工、填报进度或标记完工。请核实数据日期、实际时间和人工剩余分钟。重排后展开分析摘要中的变更检查，可按任务、基线日期范围或仅看变化筛选。计算范围中的关联与绑定分别计数。到货记录中可选预计批次转为实收。方案比较的自然时间差为外部减当前。\n\n"
            "日期示例 2026-10-01，时刻示例 2026-10-01T08:30:15。");
    })->setShortcut(QKeySequence::HelpContents);
    help->addAction("语言规范",this,[this]{source->showHelp();});

    help->addAction("关于 Planforge",this,[this]{
        QMessageBox::about(this,"关于 Planforge","Planforge · PFL 施工计划与排程");
    })->setMenuRole(QAction::AboutRole);

    source->commit=[this]{applyDraft();};
    source->renamed=[this]{refresh();};
    source->discard=[this]{source->sync(true);};
    source->navigate=[this](const text::Record &r){
        if(editing)return;
        NavigationTarget target;
        target.recordKey=navigationKey(r);
        target.kind="record";target.section=r.at.section;target.line=r.at.line;target.id=r.at.entity;
        if(r.at.section=="TASKS" || r.at.section=="EVENTS"){
            target.kind=r.at.section=="EVENTS"?"event":"task";
            target.id=r.at.entity;
        }else if(r.at.section=="RESOURCES"){
            target.kind="resource";target.id=r.at.entity;
        }else if(r.at.section=="MATERIALS"){
            target.kind="material";target.id=r.at.entity;
        }else if(r.at.section=="PROCESSES"){
            target.kind="process";target.id=r.at.entity;target.subpage="processes";
        }
        if(!navigateTo(target))statusBar()->showMessage("尚未应用、记录或引用端点缺失、改名或不唯一",5000);
    };
    connect(rows,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem *item,int column){
        if(activePage!="tasks" || !item->data(0,Qt::UserRole).isValid())return;
        rows->setCurrentItem(item);
        QString focus="basic";
        if(column==2)focus="duration";
        else if(column==12)focus="actuals";
        else if(column==14)focus="spatial";
        else if(column==15)focus="resources";
        else if(column==10)focus="resources";
        editTask(item->data(0,Qt::UserRole).toInt(),{},focus);
    });
    // No record tab; records live in a dedicated advanced dialog.
    for(auto *menu:{settings,tools,history})for(auto *a:menu->actions())
        if(a!=validateDraft && a!=cancelAction && a!=approveAction && a!=saveResult && a!=archive && a->text()!="查看只读归档")
            projectActions<<a;
    archive->setEnabled(false);
    connect(saveResult,&QAction::changed,archive,[this,archive]{archive->setEnabled(saveResult->isEnabled());});
    setupTaskMenu(edit,sibling,child,remove,production,split,flow);
    connect(tabs,&QTabWidget::currentChanged,this,[this]{
        if(routing || applyingEditingDepth)return;
        if(tabs->currentIndex()<0)return;
        for(auto it=outerPages.cbegin();it!=outerPages.cend();++it){
            if(it.value()!=tabs->currentWidget())continue;
            const Features features=editingDepth.features();
            QString sub=resolveSubpage(it.key(),rememberedSubpage(it.key()),features);
            if(sub.isEmpty()){
                // A hidden workspace can never become a normal landing page.
                navigate("tasks","tree");
                return;
            }
            navigate(it.key(),sub);
            chartPages.ensure(currentPageContent());
            updateActions();
            return;
        }
    });

    // chart context menus / double click
    for(auto *chart:QList<ChartView *>{gantt,network,single}){
        chart->setContextMenuPolicy(Qt::CustomContextMenu);
        chart->viewport()->installEventFilter(this);
    }
    // Feature gates: all ordinary entry points share one visibility/enable
    // decision derived from the editing-depth feature set. Explicit on-demand
    // navigation (summary links/error location) goes through temporary views.
    registerActionGate(workfaceCapacityAction,Feature::WorkfaceCapacity,true,true);
    for(const QString &key:{"view_resources","view_catalog","view_space","view_site"}){
        Features mask=Feature::None;
        if(key=="view_resources")mask=Feature::Crew|Feature::Equipment|Feature::ResourceCalendar;
        else if(key=="view_catalog")mask=Feature::ProcessLibrary;
        else if(key=="view_space")mask=Feature::SpaceState|Feature::TransportPath|Feature::PhaseOccupancy;
        else mask=Feature::MaterialSupply|Feature::SpaceState|Feature::ActualProgress|Feature::ActualConsumption|Feature::PhaseOccupancy;
        registerActionGate(findChild<QAction *>(key),mask,true,true);
    }
    registerActionGate(findChild<QAction *>("view_calendar"),Feature::Calendar,true,true);
    registerActionGate(findChild<QAction *>("projectCalendar"),Feature::Calendar,true,true);
    registerActionGate(recordActions.value("TRADES"),Feature::Crew,true,true);
    registerActionGate(findChild<QAction *>("siteProgressSettings"),Feature::ActualProgress,true,true);
    {
        const QMap<QString,Features> masks{
            {"PROCESSES",Feature::ProcessLibrary},{"PROCESS_LINKS",Feature::ProcessLibrary},
            {"WORK_STEPS",Feature::ProcessLibrary},{"STEP_LINKS",Feature::ProcessLibrary},
            {"SITE",Feature::WorkfaceCapacity|Feature::SpaceState|Feature::TransportPath},
            {"PATH_NODES",Feature::TransportPath},{"PATH_SEGMENTS",Feature::TransportPath},
            {"ROUTES",Feature::TransportPath},{"ROUTE_STEPS",Feature::TransportPath},
            {"SPACE_STATE",Feature::SpaceState},{"SPACE_CONDITIONS",Feature::SpaceState},
            {"SPACE_EFFECTS",Feature::SpaceState},
            {"ACTUALS",Feature::ActualProgress},{"ACTUAL_WORK",Feature::ActualProgress},
            {"ACTUAL_OCCUPANCY",Feature::ActualProgress},{"ACTUAL_CONSUMPTION",Feature::ActualProgress},
            {"MATERIALS",Feature::MaterialSupply},{"MATERIAL_DEMANDS",Feature::MaterialSupply},
            {"DELIVERIES",Feature::MaterialSupply},{"REQUIREMENTS",Feature::Crew|Feature::Equipment|Feature::WorkfaceCapacity},
            {"DEPENDENCIES",Feature::Dependencies}
        };
        for(auto it=masks.cbegin();it!=masks.cend();++it){
            if(auto *action=recordActions.value(it.key()))registerActionGate(action,it.value(),true,true);
        }
    }
    // Series/parallel/milestone editing entries belong to the logical-planning level.
    // Menu visibility itself is derived from visible children above.
    // Re-apply all gates after every refresh (updateActions calls applyFeatureGating).
    applyFeatureGating();
    // record/action states
    connect(records,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem *item){
        editRecord(records->indexOfTopLevelItem(item));
    });
    updateActions();
    debounce.setSingleShot(true);
    debounce.setInterval(250);
    connect(&watcher,&QFileSystemWatcher::fileChanged,this,[this](const QString &changedPath){
        if(qEnvironmentVariableIsSet("PF_UI_TRACE"))qInfo()<<QDateTime::currentMSecsSinceEpoch()<<"watch"<<changedPath;
        debounce.start();
    });
    connect(&watcher,&QFileSystemWatcher::directoryChanged,this,[this](const QString &changedPath){
        if(qEnvironmentVariableIsSet("PF_UI_TRACE"))qInfo()<<QDateTime::currentMSecsSinceEpoch()<<"watch"<<changedPath;
        debounce.start();
    });
    connect(&debounce,&QTimer::timeout,this,[this]{externalChange();});
    resize(1250,760);
    // initialize defaults
    setActiveState("tasks","tree");
    applyTaskColumnPrefs();
    updateProjectUsageSummary();
    applyEditingDepthUi(false);
}
}
