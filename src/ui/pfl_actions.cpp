#include "pfl_window_p.h"
#include "pfl_form_p.h"
#include <QContextMenuEvent>
#include <QMenu>
#include <QStatusBar>
#include <QScopedValueRollback>
#include <QScrollBar>

namespace pf::ui {
using namespace forms;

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
        if(currentPageContent()!=tree)return;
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
            if(!a){menu.addSeparator();continue;}
            if(a->isEnabled())commands[menu.addAction(a->icon(),a->text())]=a;
        }
        auto point=keyboard?tree->visualItemRect(tree->currentItem()).center():event->pos();
        auto *command=commands.value(menu.exec(tree->viewport()->mapToGlobal(point)));
        if(command && command->isEnabled() && before==context() && currentPageContent()==tree && tree->currentItem() &&
           tree->currentItem()->data(0,Qt::UserRole)==key)command->trigger();
    };
}

void PflWindow::setupResources(QToolBar *bar){
    auto *add=bar->addAction("新增资源");
    add->setObjectName("addResource");
    auto *edit=bar->addAction("编辑资源");
    auto *remove=bar->addAction("删除资源");
    auto *calendar=bar->addAction("资源日历");
    auto *toggle=bar->addAction("停用资源");
    toggle->setObjectName("toggleResource");
    auto *tasks=bar->addAction("关联任务");
    tasks->setToolTip("查看直接需求和实绩占用，不含自动班组分配");
    auto *search=new QLineEdit;
    search->setObjectName("resourceSearch");
    search->setPlaceholderText("搜索资源");
    search->setClearButtonEnabled(true);
    bar->insertWidget(toggle,search);
    search->setMaximumWidth(240);
    auto *type=new QComboBox;
    type->setObjectName("resourceCategory");
    type->addItem("全部类别");
    for(auto token:{"crew","equipment","inspector","workface","access","resource"})
        type->addItem(displayValue(token),token);
    bar->insertWidget(toggle,type);
    updateResourceActions=[=,this]{
        auto *item=resourcesView->currentItem();
        if(currentPageContent()!=resourcesView || (item && item->isHidden()))item=nullptr;
        bool explicitPool=currentPageContent()==resourcesView && resourcesView->property("explicitPool").toBool();
        add->setEnabled(explicitPool);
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
        if(currentPageContent()!=resourcesView || item->isHidden())return;
        resourcesView->setCurrentItem(item);
        if(edit->isEnabled())edit->trigger();
    });
    for(auto *action:{add,edit,remove,calendar,toggle,tasks})connect(action,&QAction::triggered,this,[=,this]{
        const QString id=resourcesView->currentItem()?resourcesView->currentItem()->text(0):QString();
        auto valid=[&]{
            return currentPageContent()==resourcesView && action->isEnabled() &&
                (action==add || (resourcesView->currentItem() && !resourcesView->currentItem()->isHidden() &&
                                resourcesView->currentItem()->text(0)==id));
        };
        if(editing || !valid() || !resolveDraft(true) || !valid())return;
        QScopedValueRollback lock(editing,true);
        auto before=context();
        if(action==tasks){
            QStringList names;
            const auto input=doc.snapshot();
            if(!input)return;
            for(const auto &a:input->model.tasks){
                bool found=false;
                for(const auto &q:a.requirements)found|=q.resourceId==id.mid(1).toInt();
                for(const auto &r:a.resources)found|=text::resourceId(r)==id;
                if(found)names<<activityId(a)+"  "+a.name;
            }
            for(const auto &r:doc.records())if(r.at.section.startsWith("ACTUAL") &&
                (value(r,"crew")==id || value(r,"@resource")==id))names<<value(r,"@id")+"  "+r.at.section;
            QMessageBox::information(this,id+" · 关联任务",names.empty()?"没有直接关联任务":names.join("\n"));
            return;
        }
        if(action==add || action==edit)manage(this,doc,"RESOURCES",action==add?"+":id);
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
    auto *resources=rows->addAction("资源与作业面",this,[this]{
        if(auto *item=rows->currentItem())editTask(item->data(0,Qt::UserRole).toInt(),{},"spatialResources");
    });
    auto category=[this](QString label,QString focus){
        return rows->addAction(label,this,[this,focus]{
            auto *item=rows->currentItem();
            if(!item || !item->text(0).startsWith('T') && !item->text(0).startsWith("EV"))return;
            editTask(item->data(0,Qt::UserRole).toInt(),{},focus);
        });
    };
    auto scoped=[this](QString label,QString section){
        return rows->addAction(label,this,[this,section]{
            if(editing || currentPageContent()!=rows || !rows->currentItem())return;
            auto key=rows->currentItem()->text(0);
            if(!resolveDraft(true) || currentPageContent()!=rows || !rows->currentItem() || rows->currentItem()->text(0)!=key)return;
            QScopedValueRollback lock(editing,true);
            auto before=context();
            manage(this,doc,section,{},0,{},key);
            if(before!=context())refresh();
        });
    };
    auto *links=category("前后置关系","dependencies");
    auto *materials=category("编辑材料需求","materials");
    auto *actual=scoped("填报实绩","ACTUALS");
    auto *actualObject=category("编辑实绩与工作区间","actuals");
    auto *locate=rows->addAction("定位横道图",this,[this]{
        auto *item=rows->currentItem();
        if(currentPageContent()!=rows || !item || !current || !taskRows.contains(item->data(0,Qt::UserRole).toInt()))return;
        int id=item->data(0,Qt::UserRole).toInt();
        QList<int> ancestors;
        for(auto *p=item->parent();p;p=p->parent())ancestors<<p->data(0,Qt::UserRole).toInt();
        bool event=item->text(0).startsWith("EV");
        showPage(gantt);
        if(event)for(auto *a:contentPages.value(gantt)->findChildren<QAction *>())
            if(a->text()=="里程碑")a->setChecked(true);
        for(int parent:ancestors)gantt->setCollapsed(parent,false);
        int index=0;
        for(auto row:gantt->visibleRows()){
            if(row.id==id){
                gantt->verticalScrollBar()->setValue(index*GanttWidget::RowHeight);
                auto bars=gantt->barRects(id);
                if(!bars.empty())gantt->horizontalScrollBar()->setValue(int(bars.first().left())-GanttWidget::LabelWidth-20);
                return;
            }
            ++index;
        }
        statusBar()->showMessage("当前横道图中无法定位该任务",5000);
    });
    updateTaskActions=[=,this]{
        auto *item=currentPageContent()==rows?rows->currentItem():nullptr;
        sibling->setEnabled(currentPageContent()==rows && !path.isEmpty());
        edit->setEnabled(item!=nullptr);
        remove->setEnabled(item!=nullptr);
        bool task=item && item->text(0).startsWith('T');
        child->setEnabled(task);
        bool leaf=task && !item->childCount();
        for(auto *a:{production,resources,materials,actual,actualObject})a->setEnabled(leaf);
        links->setEnabled(item && !item->childCount());
        split->setEnabled(task && resourcesView->property("explicitPool").toBool());
        flow->setEnabled(task && item->childCount() && resourcesView->property("explicitPool").toBool());
        locate->setEnabled(item && current && taskRows.contains(item->data(0,Qt::UserRole).toInt()));
    };
    connect(rows,&QTreeWidget::currentItemChanged,this,updateTaskActions);
    contextActions(rows,{edit,sibling,child,remove,nullptr,production,resources,links,materials,actual,actualObject,
                         nullptr,split,flow,nullptr,locate});
}
}
