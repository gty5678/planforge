#include "task_capabilities.h"
#include "pfl_window_p.h"
#include "pfl_form_p.h"
#include <QContextMenuEvent>
#include <QMenu>
#include <QStatusBar>
#include <QScopedValueRollback>
#include <QScrollBar>

namespace pf::ui {
using namespace forms;
BusinessContext resourceBusinessContext(Features features,const QString &subpage){
    QStringList allowed;
    if(features.testFlag(Feature::Crew))allowed<<"crew";
    if(features.testFlag(Feature::Equipment))allowed<<"equipment";
    if(features.testFlag(Feature::WorkfaceCapacity))allowed<<QString("workface")<<"resource";
    if(features.testFlag(Feature::TransportPath))allowed<<"access";
    // When any resource-owning module is open, keep the existing inspector
    // creation path; it has no separate depth of its own. An explicit empty
    // module set stays empty instead of falling back to every resource type.
    if(!allowed.isEmpty() && !allowed.contains("inspector"))allowed<<"inspector";
    QString preferred;
    if(subpage=="crew" && allowed.contains("crew"))preferred="crew";
    else if(subpage=="equipment" && allowed.contains("equipment"))preferred="equipment";
    else if(allowed.contains("equipment"))preferred="equipment";
    else preferred=allowed.value(0);
    BusinessContext context;
    context.allowedResourceTypes=allowed;
    context.defaultResourceType=preferred;
    context.createResourceType=preferred;
    context.features=features;
    return context;
}

// Use a snapshot of the menu labels. Only dispatch after rechecking the document and selection.
class RowMenu final:public QObject {
public:
    explicit RowMenu(QTreeWidget *tree):QObject(tree){tree->viewport()->installEventFilter(this);}
    std::function<void(QContextMenuEvent *)> open;
    bool eventFilter(QObject *,QEvent *event) override {
        if(event->type()!=QEvent::ContextMenu)return false;
        open(static_cast<QContextMenuEvent *>(event));
        return true;
    }
};
void PflWindow::contextActions(QTreeWidget *tree,QList<QAction *> actions){
    actions<<tree->findChild<QAction *>("locateSource");
    tree->setContextMenuPolicy(Qt::DefaultContextMenu);
    auto *handler=new RowMenu(tree);
    handler->open=[this,tree,actions](QContextMenuEvent *event){
        bool active=tree==rows?activePage=="tasks":tree==resourcesView?(activePage=="resources" && (activeSubpage=="crew" || activeSubpage=="equipment")):currentPageContent()==tree;
        if(!active)return;
        bool keyboard=event->reason()==QContextMenuEvent::Keyboard;
        if(!keyboard)tree->setCurrentItem(tree->itemAt(event->pos()));
        if(!tree->currentItem() || tree->currentItem()->isHidden())return;
        const auto key=tree->currentItem()->data(0,Qt::UserRole);
        const auto before=context();
        QMenu menu(this);
        connect(tabs,&QTabWidget::currentChanged,&menu,&QMenu::close);
        connect(tree,&QTreeWidget::currentItemChanged,&menu,&QMenu::close);
        QHash<QAction *,QAction *> commands;
        for(auto *a:actions){
            if(!a){
                if(!commands.isEmpty() && !menu.actions().isEmpty() && !menu.actions().last()->isSeparator())
                    menu.addSeparator();
                continue;
            }
            if(!a->isVisible() || !a->isEnabled())continue;
            commands[menu.addAction(a->icon(),a->text())]=a;
        }
        while(!commands.isEmpty() && !menu.actions().isEmpty() && menu.actions().last()->isSeparator())
            menu.removeAction(menu.actions().last());
        if(commands.isEmpty()){
            event->accept();
            return;
        }
        auto point=keyboard?tree->visualItemRect(tree->currentItem()).center():event->pos();
        auto *command=commands.value(menu.exec(tree->viewport()->mapToGlobal(point)));
        if(command && command->isEnabled() && before==context() && tree->currentItem() &&
           tree->currentItem()->data(0,Qt::UserRole)==key)command->trigger();
    };
}

void PflWindow::setupResources(QToolBar *bar){
    auto *add=bar->addAction("新增资源");
    add->setObjectName("addResource");
    auto *edit=bar->addAction("编辑资源");
    edit->setObjectName("editResource");
    auto *remove=bar->addAction("删除资源");
    remove->setObjectName("removeResource");
    auto *calendar=bar->addAction("资源日历");
    calendar->setObjectName("resourceCalendar");
    auto *toggle=bar->addAction("停用资源");
    toggle->setObjectName("toggleResource");
    auto *tasks=bar->addAction("关联任务");
    tasks->setObjectName("resourceTasks");
    tasks->setToolTip("查看直接需求和实绩占用，不含自动班组分配");
    auto *search=new QLineEdit;
    search->setObjectName("resourceSearch");
    search->setPlaceholderText("搜索资源");
    search->setClearButtonEnabled(true);
    bar->insertWidget(toggle,search);
    auto *type=new QComboBox;
    type->setObjectName("resourceCategory");
    type->addItem("全部类别");
    for(auto token:{"crew","equipment","inspector","workface","access","resource"})
        type->addItem(displayValue(token),token);
    bar->insertWidget(toggle,type);
    updateResourceActions=[=,this]{
        const bool resourceActive=activePage=="resources" && (activeSubpage=="crew" || activeSubpage=="equipment");
        auto *item=resourceActive?resourcesView->currentItem():nullptr;
        if(item && item->isHidden())item=nullptr;
        bool explicitPool=resourceActive && resourcesView->property("explicitPool").toBool();
        const auto createContext=resourceBusinessContext(editingDepthAppliedFeatures(),activeSubpage);
        add->setEnabled(explicitPool && !createContext.allowedResourceTypes.isEmpty());
        for(auto *action:{edit,remove,calendar,toggle})action->setEnabled(explicitPool && item);
        tasks->setEnabled(item!=nullptr);
        toggle->setText(item && item->text(5)=="否"?"启用资源":"停用资源");
    };
    filterResources=[=,this]{
        for(int i=0;i<resourcesView->topLevelItemCount();++i){
            auto *item=resourcesView->topLevelItem(i);
            QStringList fields;
            for(int c=0;c<item->columnCount();++c)fields<<item->text(c);
            item->setHidden((type->currentIndex() && type->currentText()!=item->text(2)) ||
                            !fields.join(" ").contains(search->text(),Qt::CaseInsensitive));
        }
        if(resourcesView->currentItem() && resourcesView->currentItem()->isHidden())resourcesView->setCurrentItem(nullptr);
        updateResourceActions();
    };
    connect(search,&QLineEdit::textChanged,this,filterResources);
    connect(type,&QComboBox::currentIndexChanged,this,filterResources);
    connect(resourcesView,&QTreeWidget::currentItemChanged,this,updateResourceActions);
    connect(resourcesView,&QTreeWidget::itemDoubleClicked,this,[this,edit](QTreeWidgetItem *item){
        if(activePage!="resources" || !(activeSubpage=="crew" || activeSubpage=="equipment") || item->isHidden())return;
        resourcesView->setCurrentItem(item);
        if(edit->isEnabled())edit->trigger();
    });
    for(auto *action:{add,edit,remove,calendar,toggle,tasks})connect(action,&QAction::triggered,this,[=,this]{
        const QString id=resourcesView->currentItem()?resourcesView->currentItem()->text(0):QString();
        auto valid=[&]{
            return activePage=="resources" && (activeSubpage=="crew" || activeSubpage=="equipment") && action->isEnabled() &&
                (action==add || (resourcesView->currentItem() && !resourcesView->currentItem()->isHidden() &&
                                resourcesView->currentItem()->text(0)==id));
        };
        if(editing || !valid() || !resolveDraft(true) || !valid())return;
        auto before=context();
        if(action==tasks){
            // The related-task dialog can open task properties or locate charts.
            // Run it outside the editing lock so those modal entry points are not blocked.
            resourceRelatedDialog(id);
            if(before!=context())refresh();
            return;
        }
        QScopedValueRollback lock(editing,true);
        if(action==add || action==edit)manage(this,doc,"RESOURCES",action==add?"+":id,0,{}, {},
            resourceBusinessContext(editingDepth.features(),activeSubpage));
        else if(action==calendar)calendarEditor(this,doc,id);
        else for(const auto &r:doc.records())if(r.at.section=="RESOURCES" && r.at.entity==id){
            Change change{r,{}};
            if(action==remove){
                auto refs=resourceReferences(doc,id);
                if(!refs.empty()){QMessageBox::information(this,"请先处理资源引用",refs.join("\n"));return;}
                if(QMessageBox::question(this,"删除资源","确认删除 "+id+" "+value(r,"name")+"？")!=QMessageBox::Yes)return;
            }else{
                auto next=r;
                bool disable=value(r,"enabled")!="false";
                if(disable && !confirmDisable(this,doc,id))return;
                put(next,"enabled",disable?"false":"true");
                change.after=next;
            }
            if(before==context() && valid())ok(doc.applyChanges(before.revision,{change}));
            break;
        }
        if(before!=context())refresh();
    });
    updateResourceActions();
    contextActions(resourcesView,{add,edit,remove,calendar,toggle,tasks});
}

void PflWindow::setupTaskMenu(QAction *edit,QAction *sibling,QAction *child,QAction *remove,
                              QAction *production,QAction *split,QAction *flow){
    auto category=[this](QString label,QString focus){
        return rows->addAction(label,this,[this,focus]{
            auto *item=rows->currentItem();
            if(!item || (!item->text(0).startsWith('T') && !item->text(0).startsWith("EV")))return;
            editTask(item->data(0,Qt::UserRole).toInt(),{},focus);
        });
    };
    auto *resources=category("班组与资源","resources");
    auto *spaces=category("作业面与空间","spatial");
    auto *links=category("前后置关系","dependencies");
    auto *materials=category("编辑材料需求","materials");
    auto *actual=category("施工实绩","actuals");
    auto *start=category("记录开工","reportStart");
    auto *progress=category("填报进度","reportProgress");
    auto *finish=category("标记完工","reportFinish");
    registerActionGate(resources,Feature::Crew|Feature::Equipment|Feature::WorkfaceCapacity|Feature::PhaseOccupancy,true,false);
    registerActionGate(spaces,Feature::WorkfaceCapacity|Feature::SpaceState|Feature::TransportPath|Feature::PhaseOccupancy,true,false);
    registerActionGate(links,Feature::Dependencies,true,false);
    registerActionGate(materials,Feature::MaterialSupply,true,false);
    registerActionGate(actual,Feature::ActualProgress,true,false);
    for(auto *action:{start,progress,finish})registerActionGate(action,Feature::ActualProgress,true,false);
    updateTaskActions=[=,this]{
        auto *item=activePage=="tasks"?rows->currentItem():nullptr;
        const auto features=editingDepth.features();
        auto allowed=[&](QAction *action){return actionFeatureAllowed(action);};
        sibling->setEnabled(activePage=="tasks" && !path.isEmpty());
        edit->setEnabled(item!=nullptr);
        remove->setEnabled(item!=nullptr);
        bool task=item && item->text(0).startsWith('T');
        child->setEnabled(task);
        auto caps=TaskCapabilities::forType(task?ActivityType::Construction:ActivityType::Milestone,item && item->childCount());
        for(auto *a:{production})a->setEnabled(item && caps.execution() && allowed(a));
        const bool deepActual=features.testFlag(Feature::ActualProgress);
        for(auto *a:{actual,start,progress,finish})a->setEnabled(item && caps.execution() && deepActual && allowed(a));
        const bool deepResources=features.testAnyFlags(Feature::Crew|Feature::Equipment|Feature::WorkfaceCapacity|Feature::PhaseOccupancy);
        resources->setEnabled(item && caps.execution() && deepResources && allowed(resources));
        materials->setEnabled(item && caps.execution() && features.testFlag(Feature::MaterialSupply) && allowed(materials));
        const bool deepSpace=features.testAnyFlags(Feature::WorkfaceCapacity|Feature::SpaceState|
            Feature::TransportPath|Feature::PhaseOccupancy);
        links->setEnabled(item && caps.leaf && features.testFlag(Feature::Dependencies) && allowed(links));
        spaces->setEnabled(item && caps.leaf && deepSpace && allowed(spaces));
        split->setEnabled(task && resourcesView->property("explicitPool").toBool() && allowed(split));
        flow->setEnabled(task && item->childCount() && resourcesView->property("explicitPool").toBool() && allowed(flow));
        for(auto *a:rows->actions())if(a->objectName().startsWith("locate") && a->objectName()!="locateSource")
            a->setEnabled(item && current && taskRows.contains(item->data(0,Qt::UserRole).toInt()));
    };
    connect(rows,&QTreeWidget::currentItemChanged,this,[this]{
        if(updateTaskActions)updateTaskActions();
        applyFeatureGating();
    });
    QList<QAction *> rowActions{edit,sibling,child,remove,nullptr,production,resources,spaces,links,materials,actual,start,progress,finish,
                         nullptr,split,flow,nullptr};
    for(auto *a:rows->actions()){
        if(a->objectName()=="refineTask" || a->objectName()=="shareEquipment" || a->objectName()=="generateFromTemplate")
            rowActions<<a;
    }
    for(auto *a:rows->actions())if(a->objectName().startsWith("locate") && a->objectName()!="locateSource")rowActions<<a;
    contextActions(rows,rowActions);
}
}
