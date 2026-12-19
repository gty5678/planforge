#include "pfl_window_p.h"
#include "pfl_display.h"
#include "pfl_forms.h"
#include "pfl_tools.h"
#include "pfl_history.h"
#include "pfl_form_p.h"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QStatusBar>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>

namespace pf::ui {
using namespace forms;
using NavigationTarget=PflWindow::NavigationTarget;
namespace {
QString recordKey(const text::Record &r){return r.at.entity.isEmpty()?value(r,"@id"):r.at.entity;}
QString resourceKeyFor(const Resource &r){return text::resourceId(r);}
bool selectTreeRecord(QTreeWidget *tree,const QString &id,int line,QString *reason){
    if(!tree){if(reason)*reason=QStringLiteral("目标工作区不可用");return false;}
    for(int i=0;i<tree->topLevelItemCount();++i){
        auto *item=tree->topLevelItem(i);
        bool match=false;
        if(line>0 && item->data(0,Qt::UserRole+1).toInt()==line)match=true;
        if(!id.isEmpty() && (item->data(0,Qt::UserRole).toString()==id || item->text(0)==id || item->data(0,Qt::UserRole+2).toString()==id))match=true;
        if(match){
            if(item->isHidden()){
                if(reason)*reason=QStringLiteral("目标被筛选或隐藏：")+id;
                return false;
            }
            tree->setCurrentItem(item);tree->scrollToItem(item);return true;
        }
    }
    if(reason)*reason=QStringLiteral("对象不存在、已删除或不在当前列表：")+id;
    return false;
}
QList<int> ancestorsOf(const text::ProjectDocument &doc,int id){
    QList<int> result;
    auto input=doc.snapshot();
    if(!input)return result;
    QMap<int,int> parents;
    for(const auto &a:input->model.tasks)if(a.parentId)parents[a.id]=*a.parentId;
    for(auto p=parents.find(id);p!=parents.end();p=parents.find(p.value()))result<<p.value();
    return result;
}
const text::Record *findRecord(const text::ProjectDocument &doc,const QString &section,const QString &id,int line=0){
    for(const auto &r:doc.records()){
        if(line>0 && r.at.line==line && (section.isEmpty() || r.at.section==section))return &r;
        if(!section.isEmpty() && r.at.section!=section)continue;
        if(id.isEmpty())continue;
        if(recordKey(r)==id || r.at.entity==id || value(r,"@id")==id){
            if(line>0 && r.at.line!=line)return nullptr;
            return &r;
        }
    }
    return nullptr;
}

struct EntityChoice {
    QString kind,id,name,section,detail;
};
QVector<EntityChoice> collectEntities(const text::Input &input,const text::ProjectDocument &doc){
    QVector<EntityChoice> out;
    for(const auto &a:input.model.tasks){
        auto event=a.type==ActivityType::Milestone;
        out.append({event?"event":"task",text::activityId(a),a.name,a.type==ActivityType::Milestone?"EVENTS":"TASKS",
            QString("类型 %1 · 工种 %2").arg(displayValue(token(a.type)),a.trade)});
    }
    QMap<int,Resource> pool=displayResourcePool(input);
    for(const auto &r:pool){
        bool space=r.servesAsWorkface() || r.type==ResourceType::Access;
        out.append({space?"space":"resource",text::resourceId(r),r.name,"RESOURCES",
            QString("类别 %1 · 容量 %2").arg(displayValue(token(r.type)),QString::number(r.capacity,'g',16))});
    }
    for(const auto &r:doc.records())if(r.at.section=="MATERIALS")
        out.append({"material",r.at.entity,value(r,"name"),"MATERIALS",QString("单位 %1 · 期初 %2").arg(value(r,"unit"),value(r,"opening"))});
    for(const auto &r:doc.records())if(r.at.section=="PROCESSES")
        out.append({"process",r.at.entity,value(r,"name"),"PROCESSES",QString("工种 %1 · 生产率 %2 %3/班组小时").arg(value(r,"trade"),value(r,"productivity"),value(r,"unit"))});
    for(const auto &r:doc.records()){
        const auto section=r.at.section;
        if(section=="PATH_NODES" || section=="PATH_SEGMENTS" || section=="ROUTES"){
            const auto detail=section=="PATH_NODES"?value(r,"type"):section=="ROUTES"?value(r,"trade"):
                value(r,"from")+" → "+value(r,"to")+" · "+value(r,"resource");
            const QString label=section=="PATH_NODES"?"路径节点":section=="PATH_SEGMENTS"?"路段":"路线";
            out.append({"space",r.at.entity,value(r,"name"),section,label+" · "+detail});
        }
    }
    return out;
}
QString kindLabel(const QString &kind){
    if(kind=="task")return QStringLiteral("任务");
    if(kind=="event")return QStringLiteral("事件");
    if(kind=="resource")return QStringLiteral("资源");
    if(kind=="material")return QStringLiteral("材料");
    if(kind=="process")return QStringLiteral("工序");
    if(kind=="space")return QStringLiteral("空间");
    return kind;
}
bool entitySelectorDialog(QWidget *parent,const text::ProjectDocument &doc,NavigationTarget &target,QString *reason){
    auto input=doc.snapshot();
    if(!input){if(reason)*reason="当前工程尚未通过解析";return false;}
    auto entities=collectEntities(*input,doc);
    QDialog dialog(parent);
    dialog.setObjectName("entitySelectorDialog");
    dialog.setWindowTitle("定位对象");
    auto *layout=new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel("按类型、编号和名称选择对象；同名对象以编号区分。"));
    auto *filterRow=new QHBoxLayout;
    auto *kind=new QComboBox;kind->setObjectName("entityKind");
    kind->addItem("全部类型",QString());
    for(QString k:{"task","event","resource","material","process","space"})kind->addItem(kindLabel(k),k);
    auto *search=new QLineEdit;search->setObjectName("entitySearch");
    search->setPlaceholderText("搜索编号、名称或说明");
    filterRow->addWidget(kind);filterRow->addWidget(search,1);
    layout->addLayout(filterRow);
    auto *list=new QTreeWidget;list->setObjectName("entityList");
    list->setRootIsDecorated(false);list->setAlternatingRowColors(true);
    list->setHeaderLabels({"类型","编号","名称","说明"});
    list->setColumnWidth(3,240);
    layout->addWidget(list,1);
    QVector<EntityChoice> shown;
    auto rebuild=[&]{
        shown.clear();list->clear();
        for(const auto &e:entities){
            if(kind->currentData().toString()!="" && kind->currentData().toString()!=e.kind)continue;
            auto text=e.section+" "+e.kind+" "+e.id+" "+e.name+" "+e.detail;
            if(!text.contains(search->text().trimmed(),Qt::CaseInsensitive))continue;
            shown.append(e);
            new QTreeWidgetItem(list,{kindLabel(e.kind),e.id,e.name,e.detail});
        }
    };
    QObject::connect(kind,&QComboBox::currentIndexChanged,&dialog,rebuild);
    QObject::connect(search,&QLineEdit::textChanged,&dialog,rebuild);
    rebuild();
    if(list->topLevelItemCount())list->setCurrentItem(list->topLevelItem(0));
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("定位");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    buttons->button(QDialogButtonBox::Ok)->setObjectName("entityLocate");
    layout->addWidget(buttons);
    auto accepted=[&]{
        int i=list->indexOfTopLevelItem(list->currentItem());
        if(i<0 || i>=shown.size()){if(reason)*reason="请选择一个对象";return;}
        target.kind=shown[i].kind;target.id=shown[i].id;target.section=shown[i].section;
    };
    // Double-click accepts; the owning window performs navigation after the dialog.
    QObject::connect(list,&QTreeWidget::itemDoubleClicked,&dialog,[&]{accepted();if(!target.id.isEmpty())dialog.accept();});
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{accepted();if(!target.id.isEmpty())dialog.accept();});
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    dialog.resize(620,460);
    return dialog.exec()==QDialog::Accepted && !target.id.isEmpty();
}
}

QStringList PflWindow::navigationKey(const text::Record &row){
    QStringList key{row.at.section};
    for(const auto &field:text::sectionArguments().value(row.at.section))
        key<<row.fields.value(field).value;
    if(row.at.section=="ACTUAL_WORK" || row.at.section=="ACTUAL_OCCUPANCY")
        key<<value(row,"start")<<value(row,"finish");
    if(row.at.section=="ACTUAL_CONSUMPTION" || row.at.section=="DELIVERIES")
        key<<value(row,"time")<<value(row,"source");
    return key;
}

bool PflWindow::openEntitySelector(){
    if(path.isEmpty()||!doc.snapshot()){statusBar()->showMessage("请先打开工程",5000);return false;}
    if(source->dirty()){auto g=guardDraft();if(g==Guard::Cancel)return false;}
    NavigationTarget target;
    QString reason;
    if(!entitySelectorDialog(this,doc,target,&reason)){
        if(!reason.isEmpty())statusBar()->showMessage(reason,6000);
        return false;
    }
    return navigateTo(target,&reason);
}

bool PflWindow::navigateTo(const NavigationTarget &target,QString *outsideReason){
    auto fail=[&](const QString &message){
        if(outsideReason)*outsideReason=message;
        statusBar()->showMessage(message,6000);
        return false;
    };
    if(target.readOnly || target.sourceTag=="history" || target.sourceTag=="archive")
        return fail("历史或归档对象为只读视图，不能定位或修改当前工程");
    if(path.isEmpty()||!doc.snapshot())return fail("尚未打开工程，无法定位对象");
    if(source->dirty()){
        auto guard=guardDraft();
        if(guard==Guard::Cancel)return fail("源码草稿尚未应用，已取消定位");
    }
    auto input=doc.snapshot();
    if(!input)return fail("当前工程无效，无法定位");
    QString kind=target.kind,id=target.id;
    // Explicit object navigation may temporarily expand a hidden feature,
    // page and subpage needed by the target; long-term preferences and depth
    // are never modified, and the temporary banner offers a return action.
    Feature temporaryNeed=Feature::None;
    QString temporaryPage,temporarySubpage;
    bool closeTemporaryAfterDialog=false;
    auto spaceNeed=[](const QString &section){
        if(section=="PATH_NODES" || section=="PATH_SEGMENTS" || section=="ROUTES")return Feature::TransportPath;
        if(section=="SPACE_STATE" || section=="SPACE_CONDITIONS" || section=="SPACE_EFFECTS")return Feature::SpaceState;
        return Feature::WorkfaceCapacity;
    };
    if(kind=="task" || kind=="event" || (kind=="record" && (target.section=="TASKS"||target.section=="EVENTS"))){
        if(target.subpage==ActualsPage){
            temporaryNeed=Feature::ActualProgress;
            temporaryPage="tasks";temporarySubpage="tree";closeTemporaryAfterDialog=true;
        }
    }else if(kind=="material" || (kind=="record" && target.section=="MATERIALS")){
        temporaryNeed=Feature::MaterialSupply;temporaryPage="resources";temporarySubpage="materials";
    }else if(kind=="process" || (kind=="record" && (target.section=="PROCESSES"||target.section=="WORK_STEPS"||target.section=="STEP_LINKS"||target.section=="PROCESS_LINKS"))){
        temporaryNeed=Feature::ProcessLibrary;temporaryPage="catalog";
        const auto sec=target.section.isEmpty()?"PROCESSES":target.section;
        temporarySubpage=sec=="WORK_STEPS"?"steps":sec=="STEP_LINKS"?"step_links":sec=="PROCESS_LINKS"?"links":"processes";
    }else if(kind=="space" || (kind=="record" && QStringList{"PATH_NODES","PATH_SEGMENTS","ROUTES","SPACE_STATE","SPACE_CONDITIONS","SPACE_EFFECTS","RESOURCES"}.contains(target.section))){
        QString section=target.section;
        if(section=="RESOURCES")section="RESOURCES";
        else if(section.isEmpty() && !target.subpage.isEmpty()){
            static const QHash<QString,QString> map{{"workfaces","RESOURCES"},{"nodes","PATH_NODES"},{"segments","PATH_SEGMENTS"},
                {"routes","ROUTES"},{"states","SPACE_STATE"},{"conditions","SPACE_CONDITIONS"},{"effects","SPACE_EFFECTS"}};
            section=map.value(target.subpage);
        }
        if(section.isEmpty())section="RESOURCES";
        temporaryNeed=spaceNeed(section);
        temporaryPage="space";
        temporarySubpage=section=="RESOURCES"?"workfaces":section=="PATH_NODES"?"nodes":section=="PATH_SEGMENTS"?"segments":
            section=="ROUTES"?"routes":section=="SPACE_STATE"?"states":section=="SPACE_CONDITIONS"?"conditions":"effects";
    }else if(kind=="resource" || (kind=="record" && target.section=="RESOURCES")){
        auto pool=displayResourcePool(*input);
        const Resource *res=nullptr;
        for(const auto &r:pool)if(resourceKeyFor(r)==id){res=&r;break;}
        if(res){
            if(res->servesAsWorkface() || res->type==ResourceType::Access){
                temporaryNeed=Feature::WorkfaceCapacity;temporaryPage="space";temporarySubpage="workfaces";
            }else if(res->type==ResourceType::Crew){
                temporaryNeed=Feature::Crew;temporaryPage="resources";temporarySubpage="crew";
            }else if(res->type==ResourceType::Equipment){
                temporaryNeed=Feature::Equipment;temporaryPage="resources";temporarySubpage="equipment";
            }
        }
    }
    bool startedTemporary=false;
    if(temporaryNeed!=Feature::None && !editingDepth.features().testAnyFlags(temporaryNeed)){
        if(closeTemporaryAfterDialog && temporaryView.active){
            // Already inside a temporary session: extend the temporary feature set.
            editingDepth.temporary|=temporaryNeed;
            applyEditingDepthUi(false);
        }else if(beginTemporaryView(temporaryPage,temporarySubpage,
                 temporaryNeed,closeTemporaryAfterDialog?QString("actualStatus"):QString())){
            startedTemporary=true;
        }
    }
    if(!target.subpage.isEmpty()){
        const bool supported=((kind=="task" || kind=="event") &&
            QStringList{"properties",ActualsPage,"gantt","dual","single"}.contains(target.subpage))
            || (kind=="resource" && target.subpage=="calendar")
            || (kind=="process" && target.subpage=="processes")
            || (kind=="space" && QStringList{"workfaces","nodes","segments","routes","states","conditions","effects"}.contains(target.subpage));
        if(!supported)return fail("不支持的定位子页："+target.subpage);
    }
    if(!target.recordKey.isEmpty() && target.recordKey.first()!=target.section)
        return fail("记录类型与定位目标不匹配");
    if(kind=="record" || kind=="rule"){
        if(target.line>0 && ((id.isEmpty() && target.recordKey.isEmpty()) || target.section=="DEPENDENCIES" || target.section.startsWith("SPACE_"))){
            const text::Record *found=nullptr;
            for(const auto &r:doc.records())if(r.at.line==target.line && (target.section.isEmpty()||r.at.section==target.section)){found=&r;break;}
            if(!found || (!id.isEmpty() && id!=recordKey(*found)))return fail("记录已删除或工程已变化，无法定位");
            id=recordKey(*found);
            if(target.section=="DEPENDENCIES"){
                const auto predecessor=value(*found,"@id");
                const auto successor=value(*found,"@to");
                if(predecessor.isEmpty()||successor.isEmpty())return fail("依赖端点缺失，无法定位任务");
                NavigationTarget nav;nav.kind=predecessor.startsWith("EV")?"event":"task";nav.id=predecessor;
                if(!navigateTo(nav,outsideReason))return false;
                statusBar()->showMessage(QString("已定位依赖关系的任务 %1 → %2").arg(predecessor,successor),4000);
                return true;
            }
        }
    }
    if(kind=="task" || kind=="event" || (kind=="record" && (target.section=="TASKS"||target.section=="EVENTS"))){
        const Activity *found=nullptr;
        for(const auto &a:input->model.tasks)if(text::activityId(a)==id){found=&a;break;}
        if(!found){
            // Accept T<number>/EV<number> resolved by line for raw records.
            if(kind=="record"){
                for(const auto &a:input->model.tasks){
                    if(a.type==ActivityType::Milestone && target.section=="EVENTS" && text::activityId(a)==id){found=&a;break;}
                    if(a.type!=ActivityType::Milestone && target.section=="TASKS" && text::activityId(a)==id){found=&a;break;}
                }
            }
        }
        if(!found)return fail("任务或事件不存在或已删除："+id);
        const int num=found->id;
        auto *item=taskRows.value(num,nullptr);
        if(!item)return fail("任务未出现在当前任务树："+id);
        navigate("tasks","tree");
        for(int parent:ancestorsOf(doc,num))if(auto *p=taskRows.value(parent))p->setExpanded(true);
        item->setExpanded(true);
        rows->setCurrentItem(item);rows->scrollToItem(item);
        if(target.subpage==ActualsPage){editTask(num,{},ActualsPage);if(startedTemporary)endTemporaryView();return true;}
        if(target.subpage=="properties"){editTask(num);if(startedTemporary)endTemporaryView();return true;}
        if(target.subpage=="gantt"||target.subpage=="dual"||target.subpage=="single")return locateTaskInChart(num,target.subpage);
        return true;
    }
    if(kind=="resource" || (kind=="record" && target.section=="RESOURCES")){
        auto pool=displayResourcePool(*input);
        const Resource *res=nullptr;
        for(const auto &r:pool)if(resourceKeyFor(r)==id){res=&r;break;}
        if(!res)return fail("资源不存在或已删除："+id);
        const auto key=resourceKeyFor(*res);
        if(res->servesAsWorkface() || res->type==ResourceType::Access){
            navigate("space","workfaces");
            QString reason;
            if(!selectTreeRecord(spaceResourceView,key,target.line,&reason))return fail(reason);
            return true;
        }
        const bool crew=res->type==ResourceType::Crew;
        if(target.subpage=="calendar"){
            navigate("resources",crew?"crew":"equipment");
            auto rev=doc.revision();
            calendarEditor(this,doc,key);
            if(doc.revision()!=rev)refresh();
            if(startedTemporary)endTemporaryView();
            return true;
        }
        navigate("resources",crew?"crew":"equipment");
        auto *search=findChild<QLineEdit *>("resourceSearch");
        bool cleared=false;
        if(search && !search->text().isEmpty()){search->clear();cleared=true;}
        if(auto *type=findChild<QComboBox *>("resourceCategory")){
            QSignalBlocker block(type);
            const QString token=pf::token(res->type);
            int index=type->findData(token);
            type->setCurrentIndex(index>=0?index:0);
        }
        if(filterResources)filterResources();
        bool selected=false;
        for(int i=0;i<resourcesView->topLevelItemCount();++i)
            if(resourcesView->topLevelItem(i)->text(0)==key){resourcesView->setCurrentItem(resourcesView->topLevelItem(i));resourcesView->scrollToItem(resourcesView->currentItem());selected=true;break;}
        if(!selected)return fail("资源不在当前列表或被筛选隐藏："+key);
        if(cleared)statusBar()->showMessage("已清除资源筛选以定位 "+key,4000);
        return true;
    }
    if(kind=="material" || (kind=="record" && target.section=="MATERIALS")){
        const auto *res=findRecord(doc,"MATERIALS",id,target.line);
        if(!res)return fail("材料不存在或已删除："+id);
        navigate("resources","materials");
        QString reason;
        if(!selectTreeRecord(resourceMaterialsView,recordKey(*res),target.line,&reason))return fail(reason);
        return true;
    }
    if(kind=="process" || (kind=="record" && (target.section=="PROCESSES"||target.section=="WORK_STEPS"||target.section=="STEP_LINKS"||target.section=="PROCESS_LINKS"))){
        const auto section=target.section.isEmpty()?"PROCESSES":target.section;
        if(section=="PROCESSES"){
            const text::Record *found=findRecord(doc,"PROCESSES",id,target.line);
            if(!found)return fail("工序不存在或已删除："+id);
            navigate("catalog","processes");
            QString reason;
            if(!selectTreeRecord(catalogProcessView,recordKey(*found),0,&reason))return fail(reason);
            return true;
        }
        const text::Record *found=findRecord(doc,section,id,target.line);
        if(!found){
            if(section=="PROCESS_LINKS" || section=="STEP_LINKS")return fail("派生规则来源不存在或已删除，不能定位记录");
            return fail("工序步骤或关系不存在："+id);
        }
        const QString sub=section=="WORK_STEPS"?"steps":section=="STEP_LINKS"?"step_links":"links";
        navigate("catalog",sub);
        auto *view=section=="WORK_STEPS"?catalogStepView:section=="STEP_LINKS"?catalogStepLinkView:catalogLinkView;
        QString reason;
        if(!selectTreeRecord(view,id,target.line,&reason))return fail(reason);
        return true;
    }
    if(kind=="space" || (kind=="record" && QStringList{"PATH_NODES","PATH_SEGMENTS","ROUTES","SPACE_STATE","SPACE_CONDITIONS","SPACE_EFFECTS","RESOURCES"}.contains(target.section))){
        QString section=target.section;
        if(section.isEmpty() && !target.subpage.isEmpty()){
            static const QHash<QString,QString> map{{"workfaces","RESOURCES"},{"nodes","PATH_NODES"},{"segments","PATH_SEGMENTS"},
                {"routes","ROUTES"},{"states","SPACE_STATE"},{"conditions","SPACE_CONDITIONS"},{"effects","SPACE_EFFECTS"}};
            section=map.value(target.subpage);
        }
        if(section.isEmpty())section=target.subpage.isEmpty()?"RESOURCES":QString();
        if(section=="RESOURCES"){
            auto pool=displayResourcePool(*input);
            const Resource *res=nullptr;
            for(const auto &r:pool)if(resourceKeyFor(r)==id){res=&r;break;}
            if(!res || !(res->servesAsWorkface() || res->type==ResourceType::Access))return fail("作业面或通道不存在或已删除："+id);
            navigate("space","workfaces");
            QString reason;
            if(!selectTreeRecord(spaceResourceView,resourceKeyFor(*res),target.line,&reason))return fail(reason);
            return true;
        }
        static const QHash<QString,QString> subMap{{"RESOURCES","workfaces"},{"PATH_NODES","nodes"},{"PATH_SEGMENTS","segments"},
            {"ROUTES","routes"},{"SPACE_STATE","states"},{"SPACE_CONDITIONS","conditions"},{"SPACE_EFFECTS","effects"}};
        if(!subMap.contains(section))return fail("对象不属于空间与路径工作区");
        const bool pathEntity=section=="PATH_NODES" || section=="PATH_SEGMENTS" || section=="ROUTES";
        if(pathEntity && !findRecord(doc,section,id))return fail("路径对象不存在："+id);
        if(!pathEntity && target.line>0){
            const auto *rec=findRecord(doc,section,{},target.line);
            if(!rec)return fail("空间记录已删除或工程已变化");
        }
        navigate("space",subMap.value(section));
        QTreeWidget *view=section=="PATH_NODES"?spaceNodeView:section=="PATH_SEGMENTS"?spaceSegmentView:
            section=="ROUTES"?spaceRouteView:section=="SPACE_STATE"?spaceStateView:
            section=="SPACE_CONDITIONS"?spaceConditionView:spaceEffectView;
        QString reason;
        if(!selectTreeRecord(view,id,pathEntity?0:target.line,&reason)){
            // Still allow selecting the first row when no specific id was supplied.
            if(id.isEmpty() && view && view->topLevelItemCount()){view->setCurrentItem(view->topLevelItem(0));return true;}
            return fail(reason);
        }
        return true;
    }
    // Advanced records use a section-qualified key. A task ID alone is not
    // unique for resource requirements, intervals or consumption records.
    if(kind!="record" || target.section.isEmpty())return fail("不支持的记录类型");
    QList<QTreeWidgetItem *> matches;
    for(int i=0;i<records->topLevelItemCount();++i){
        auto *row=records->topLevelItem(i);
        if(row->data(0,RecordSection)!=target.section)continue;
        if(!id.isEmpty() && row->data(0,RecordId)!=id)continue;
        if(!target.recordKey.isEmpty() && row->data(0,RecordKey).toStringList()!=target.recordKey)continue;
        matches<<row;
    }
    // Only use a current source line for records without a unique key.
    const bool partialKey=target.recordKey.isEmpty() && target.section!="ACTUALS";
    if(matches.size()>1 || (id.isEmpty() && target.recordKey.isEmpty()) || (partialKey && target.line>0))
        matches.removeIf([&](auto *row){return row->data(0,RecordLine).toInt()!=target.line;});
    if(matches.size()!=1)return fail("记录不存在或无法唯一定位："+id);
    openAdvancedRecords();
    records->setCurrentItem(matches.first());
    records->scrollToItem(matches.first());
    return true;
}

bool PflWindow::locateTaskInChart(int id,const QString &chartSubpage){
    if(!current){statusBar()->showMessage("当前没有有效排程结果",5000);return false;}
    auto input=doc.snapshot();
    if(!input || !std::any_of(input->model.tasks.cbegin(),input->model.tasks.cend(),[id](const Activity &a){return a.id==id;}))return false;
    const QString sub=chartSubpage=="dual"?QStringLiteral("dual"):chartSubpage=="single"?QStringLiteral("single"):QStringLiteral("gantt");
    navigate("charts",sub);
    if(sub=="gantt"){
        chartPages.ensure(gantt);
        if(!gantt->revealTask(id)){
            bool milestone=false;
            for(const auto &a:input->model.tasks)if(a.id==id && a.type==ActivityType::Milestone){milestone=true;break;}
            if(milestone){
                if(auto *controls=findChild<QToolBar *>("ganttControls"))for(auto *a:controls->findChildren<QAction *>())
                    if(a->text()=="里程碑" && a->isCheckable() && !a->isChecked())a->setChecked(true);
                if(!gantt->revealTask(id)){
                    statusBar()->showMessage("当前横道图层级或筛选隐藏该任务，请调整层级或展开后重试",5000);
                    return false;
                }
                statusBar()->showMessage("已启用里程碑显示以定位该事件",4000);
            }else{
                statusBar()->showMessage("当前横道图层级或筛选隐藏该任务，请调整层级后重试",5000);
                return false;
            }
        }
        int row=gantt->rowIndex(id);
        if(row<0)return false;
        int y=row*GanttWidget::RowHeight;
        gantt->verticalScrollBar()->setValue(std::max(0,y-(gantt->viewport()->height()-GanttWidget::HeaderHeight)/2));
        auto bars=gantt->barRects(id);
        if(!bars.isEmpty()){
            int x=int(bars.first().center().x())-(GanttWidget::LabelWidth+(gantt->viewport()->width()-GanttWidget::LabelWidth)/2);
            gantt->horizontalScrollBar()->setValue(std::max(0,x));
        }
        return true;
    }
    NetworkWidget *chart=sub=="single"?single:network;
    chartPages.ensure(chart);
    if(!chart->revealTask(id)){
        statusBar()->showMessage("当前网络图层级筛选隐藏该任务，请切换层级后重试",5000);
        return false;
    }
    auto nodes=chart->nodeGeometry();
    if(!nodes.contains(id))return false;
    auto center=nodes.value(id).body.center();
    chart->horizontalScrollBar()->setValue(std::max(0,int(center.x())-(chart->viewport()->width()-NetworkWidget::LeftMargin)/2));
    chart->verticalScrollBar()->setValue(std::max(0,int(center.y())-chart->viewport()->height()/2));
    return true;
}

void PflWindow::showTaskScheduleReason(int id){
    auto input=doc.snapshot();
    if(!input)return;
    const Activity *task=nullptr;
    for(const auto &a:input->model.tasks)if(a.id==id){task=&a;break;}
    if(!task)return;
    QDialog dialog(this);
    dialog.setObjectName("scheduleReasonDialog");
    dialog.setWindowTitle("排程原因 · "+text::activityId(*task)+" "+task->name);
    auto *layout=new QVBoxLayout(&dialog);
    auto *text=new QPlainTextEdit;
    text->setObjectName("scheduleReasonText");
    text->setReadOnly(true);
    QStringList lines;
    if(!current)lines<<QStringLiteral("尚未计算排程。请点击“计算排程”。");
    else{
        lines<<QStringLiteral("结果状态：%1").arg(current->stale?"已过期":current->inputDigest==text::fingerprint(*input)?"有效":"过期");
        if(current->pending.contains(id))lines<<QStringLiteral("待排原因：")+current->pending[id];
        if(current->reasons.contains(id))lines<<QStringLiteral("排程原因：")+current->reasons[id];
        if(current->dates.contains(id))lines<<QStringLiteral("预测：%1 → %2").arg(text::timestamp(current->dates[id].start),text::timestamp(current->dates[id].finish));
        for(const auto &c:current->conflicts.value(id)){
            QStringList blockers;for(int other:c.blockers)blockers<<QString::number(other);
            QString line=QStringLiteral("约束 %1：%2 → %3").arg(c.code,text::timestamp(c.window.start),text::timestamp(c.window.finish));
            if(c.required)line+=QStringLiteral("，需要 %1").arg(*c.required);
            if(c.available)line+=QStringLiteral("，可用 %1").arg(*c.available);
            if(!blockers.isEmpty())line+=QStringLiteral("，阻塞任务 ")+blockers.join("、");
            lines<<line;
        }
        if(lines.size()==1)lines<<QStringLiteral("本次排程未报告该任务的待排原因或冲突。");
    }
    text->setPlainText(lines.join("\n"));
    layout->addWidget(text,1);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(620,420);
    dialog.exec();
}

void PflWindow::showTaskResources(int id){
    auto input=doc.snapshot();
    if(!input)return;
    const Activity *task=nullptr;
    for(const auto &a:input->model.tasks)if(a.id==id){task=&a;break;}
    if(!task)return;
    QMap<int,Resource> pool=displayResourcePool(*input);
    QDialog dialog(this);
    dialog.setObjectName("taskResourcesDialog");
    dialog.setWindowTitle("关联资源 · "+text::activityId(*task)+" "+task->name);
    auto *layout=new QVBoxLayout(&dialog);
    auto *tree=new QTreeWidget;
    tree->setRootIsDecorated(false);tree->setAlternatingRowColors(true);
    tree->setHeaderLabels({"资源","名称","来源","需求/分配"});
    QSet<int> listed;
    auto append=[&](int rid,const QString &source,const QString &demand){
        if(!rid)return;
        auto r=pool.value(rid);
        auto *item=new QTreeWidgetItem(tree,{text::resourceId(r),r.name,source,demand});
        item->setData(0,Qt::UserRole,text::resourceId(r));
        listed.insert(rid);
    };
    for(const auto &q:task->requirements)append(q.resourceId,"资源需求",QString::number(q.demand,'g',12));
    for(const auto &r:task->resources)append(r.id,"直接绑定",QString::number(r.demand,'g',12));
    if(current && current->crewAssignments.contains(id))append(current->crewAssignments[id],"排程分配班组","");
    if(task->execution.actualCrewId)append(*task->execution.actualCrewId,"实际班组","");
    for(auto [rid,spans]:task->execution.actualOccupancy.asKeyValueRange())append(rid,"实际占用",QString::number(spans.size())+" 段");
    if(tree->topLevelItemCount()==0)new QTreeWidgetItem(tree,{"—","没有直接关联资源","—","—"});
    for(int c=0;c<4;++c)tree->resizeColumnToContents(c);
    layout->addWidget(tree,1);
    auto *buttons=new QHBoxLayout;
    auto *locate=new QPushButton("定位资源");locate->setObjectName("locateTaskResource");
    auto *calendar=new QPushButton("资源日历");calendar->setObjectName("taskResourceCalendar");
    auto *open=new QPushButton("打开任务属性");open->setObjectName("openTaskFromResources");
    auto *close=new QPushButton("关闭");
    buttons->addWidget(locate);buttons->addWidget(calendar);buttons->addWidget(open);buttons->addStretch();buttons->addWidget(close);
    layout->addLayout(buttons);
    auto currentResource=[&]{
        auto *item=tree->currentItem();
        return item && item->data(0,Qt::UserRole).isValid()?item->data(0,Qt::UserRole).toString():QString();
    };
    connect(tree,&QTreeWidget::itemDoubleClicked,this,[&](QTreeWidgetItem *,int){locate->click();});
    connect(close,&QPushButton::clicked,&dialog,&QDialog::reject);
    connect(locate,&QPushButton::clicked,&dialog,[&]{
        auto rid=currentResource();if(rid.isEmpty())return;
        NavigationTarget t;t.kind="resource";t.id=rid;
        if(navigateTo(t))dialog.accept();
    });
    connect(calendar,&QPushButton::clicked,&dialog,[&]{
        auto rid=currentResource();if(rid.isEmpty())return;
        auto rev=doc.revision();
        calendarEditor(&dialog,doc,rid);
        if(doc.revision()!=rev)refresh();
    });
    connect(open,&QPushButton::clicked,&dialog,[&]{
        dialog.accept();
        NavigationTarget t;t.kind=task->type==ActivityType::Milestone?"event":"task";t.id=text::activityId(*task);
        if(navigateTo(t)){auto *it=rows->currentItem();if(it)editTask(id);}
    });
    dialog.resize(620,390);
    dialog.exec();
}

void PflWindow::resourceRelatedDialog(const QString &resourceId){
    auto input=doc.snapshot();
    if(!input)return;
    auto pool=displayResourcePool(*input);
    const auto res=pool.value(resourceId.mid(1).toInt(),Resource{});
    QMap<QString,QStringList> links;
    for(const auto &r:doc.records()){
        if(r.at.section=="ACTUALS" && value(r,"crew")==resourceId)links[value(r,"@id")]<<QStringLiteral("实际班组");
        if(value(r,"@resource")!=resourceId)continue;
        if(r.at.section=="REQUIREMENTS")links[value(r,"@id")]<<QStringLiteral("资源需求");
        else if(r.at.section=="ACTUAL_OCCUPANCY")links[value(r,"@id")]<<QStringLiteral("实际占用");
        else if(r.at.section=="SPACE_CONDITIONS")links[value(r,"@id")]<<QStringLiteral("空间前提");
        else if(r.at.section=="SPACE_EFFECTS")links[value(r,"@id")]<<QStringLiteral("完成效果");
    }
    QMap<QString,QString> taskNames;
    for(const auto &a:input->model.tasks)taskNames[text::activityId(a)]=a.name;
    for(const auto &a:input->model.tasks)for(const auto &b:a.resources)if(text::resourceId(b)==resourceId)links[text::activityId(a)]<<QStringLiteral("直接绑定");
    QDialog dialog(this);
    dialog.setObjectName("resourceRelatedDialog");
    dialog.setWindowTitle("关联任务 · "+resourceId+(res.name.isEmpty()?QString():" "+res.name));
    auto *layout=new QVBoxLayout(&dialog);
    auto *tree=new QTreeWidget;
    tree->setObjectName("resourceRelatedTasks");
    tree->setRootIsDecorated(false);tree->setAlternatingRowColors(true);
    tree->setHeaderLabels({"任务/事件","名称","关联方式"});
    for(auto [id,list]:links.asKeyValueRange()){
        list.removeDuplicates();
        auto *item=new QTreeWidgetItem(tree,{id,taskNames.value(id),list.join("、")});
        item->setData(0,Qt::UserRole,id);
    }
    if(tree->topLevelItemCount()==0)new QTreeWidgetItem(tree,{"—","没有关联任务或事件",""});
    for(int c=0;c<3;++c)tree->resizeColumnToContents(c);
    layout->addWidget(tree,1);
    auto *buttons=new QHBoxLayout;
    auto *locate=new QPushButton("定位任务");locate->setObjectName("resourceLocateTask");
    auto *properties=new QPushButton("打开任务属性");properties->setObjectName("resourceOpenTask");
    auto *gantt=new QPushButton("定位横道图");gantt->setObjectName("resourceLocateGantt");
    auto *calendar=new QPushButton("资源日历…");
    auto *close=new QPushButton("关闭");
    buttons->addWidget(locate);buttons->addWidget(properties);buttons->addWidget(gantt);buttons->addWidget(calendar);buttons->addStretch();buttons->addWidget(close);
    layout->addLayout(buttons);
    auto selectedId=[&]{
        auto *item=tree->currentItem();
        return item && item->data(0,Qt::UserRole).isValid()?item->data(0,Qt::UserRole).toString():QString();
    };
    connect(close,&QPushButton::clicked,&dialog,&QDialog::reject);
    connect(tree,&QTreeWidget::itemDoubleClicked,locate,&QPushButton::click);
    connect(locate,&QPushButton::clicked,&dialog,[&]{
        auto id=selectedId();if(id.isEmpty())return;
        NavigationTarget t;t.kind=id.startsWith("EV")?"event":"task";t.id=id;
        if(navigateTo(t))dialog.accept();
    });
    connect(properties,&QPushButton::clicked,&dialog,[&]{
        auto id=selectedId();if(id.isEmpty())return;
        NavigationTarget t;t.kind=id.startsWith("EV")?"event":"task";t.id=id;
        dialog.accept();
        if(navigateTo(t))editTask(id.mid(id.startsWith("EV")?2:1).toInt());
    });
    connect(gantt,&QPushButton::clicked,&dialog,[&]{
        auto id=selectedId();if(id.isEmpty())return;
        dialog.accept();
        NavigationTarget t;t.kind=id.startsWith("EV")?"event":"task";t.id=id;
        if(navigateTo(t))locateTaskInChart(id.mid(id.startsWith("EV")?2:1).toInt(),"gantt");
    });
    connect(calendar,&QPushButton::clicked,&dialog,[&]{
        auto rev=doc.revision();
        calendarEditor(&dialog,doc,resourceId);
        if(doc.revision()!=rev)refresh();
    });
    dialog.resize(620,400);
    dialog.exec();
}

void PflWindow::applyTaskColumnPrefs(){
    applyTaskColumns(rows,loadTaskColumns(preferenceKey()));
    if(rows && rows->header()){
        const auto features=editingDepth.features();
        for(const auto &def:taskColumnDefs())
            if(!columnVisible(def.logical,features))rows->header()->setSectionHidden(def.logical,true);
    }
}

bool PflWindow::eventFilter(QObject *watched,QEvent *event){
    if(event->type()==QEvent::ContextMenu || event->type()==QEvent::MouseButtonDblClick){
        ChartView *chart=nullptr;
        QPoint pos;
        if(event->type()==QEvent::ContextMenu){
            auto *e=static_cast<QContextMenuEvent *>(event);
            pos=e->pos();
        }else{
            auto *e=static_cast<QMouseEvent *>(event);
            if(e->button()!=Qt::LeftButton)return QMainWindow::eventFilter(watched,event);
            pos=e->position().toPoint();
        }
        for(auto *c:QList<ChartView *>{gantt,network,single})if(c->viewport()==watched){chart=c;break;}
        if(!chart)return QMainWindow::eventFilter(watched,event);
        bool ambiguous=false;
        int id=0;
        if(auto *g=qobject_cast<GanttWidget *>(chart))id=g->hitTaskAt(pos);
        else if(auto *n=qobject_cast<NetworkWidget *>(chart))id=n->hitTaskAt(pos,&ambiguous);
        if(ambiguous){
            statusBar()->showMessage("多个对象重叠，请从任务树定位",5000);
            return true;
        }
        if(!id || !current)return true;
        auto input=doc.snapshot();
        if(!input)return true;
        const Activity *task=nullptr;
        for(const auto &a:input->model.tasks)if(a.id==id){task=&a;break;}
        if(!task)return true;
        const bool editable=current && !current->stale && current->inputDigest==text::fingerprint(*input);
        if(event->type()==QEvent::MouseButtonDblClick){
            if(!editable)return true;
            editTask(id,{},QString(),true);
            return true;
        }
        QMenu menu(this);
        menu.setObjectName("chartContextMenu");
        auto *locate=menu.addAction("在任务树中定位");
        auto *props=menu.addAction("打开任务属性");
        auto *deps=menu.addAction("查看前后置");
        auto *reason=menu.addAction("排程原因");
        auto *resources=menu.addAction("关联资源");
        menu.addSeparator();
        auto *sourceAction=menu.addAction("定位 PFL 源码");
        auto *reasonAction=current?reason:nullptr;
        props->setEnabled(editable);
        deps->setEnabled(editable);
        if(reason)reason->setEnabled(current.has_value());
        // Source record lookup
        const auto key=text::activityId(*task);
        const text::Record *record=nullptr;
        for(const auto &r:doc.records())if((r.at.section=="TASKS"||r.at.section=="EVENTS") && r.at.entity==key){record=&r;break;}
        sourceAction->setEnabled(record!=nullptr);
        Q_UNUSED(reasonAction);
        auto *chosen=menu.exec(chart->viewport()->mapToGlobal(pos));
        if(!chosen)return true;
        if(chosen==locate){
            NavigationTarget t;t.kind="task";t.id=key;navigateTo(t);
        }else if(chosen==props){
            editTask(id,{},QString(),true);
        }else if(chosen==deps){
            editTask(id,{},"dependencies",true);
        }else if(chosen==reason){
            showTaskScheduleReason(id);
        }else if(chosen==resources){
            showTaskResources(id);
        }else if(chosen==sourceAction && record){
            source->sync();
            if(source->locateRecord(*record))navigate("source","editor");
            else statusBar()->showMessage("工程已改变或无法唯一定位源码",5000);
        }
        return true;
    }
    return QMainWindow::eventFilter(watched,event);
}

} // namespace pf::ui
