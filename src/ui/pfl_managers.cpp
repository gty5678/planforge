#include "pfl_form_p.h"
#include "pfl_tools.h"
#include <QCloseEvent>

namespace pf::ui {
using namespace forms;
void importProcesses(QWidget *parent,ProjectDocument &doc){
    auto rev=doc.revision();
    auto file=QFileDialog::getOpenFileName(parent,"复制其他工程的工序库",{},"PFL (*.pfl)");
    if(file.isEmpty())return;
    ProjectDocument source;
    if(!checked(parent,source.open(file)))return;
    auto changes=doc.copyProcesses(source);
    if(changes.empty()){QMessageBox::information(parent,"工序库","所选工程没有可复制的工序。");return;}
    QStringList preview;
    for(const auto &change:changes)if(change.after->at.section=="PROCESSES")
        preview<<change.after->at.entity+" "+value(*change.after,"name");
    QMessageBox prompt(QMessageBox::Question,"复制工序库",
        QString("复制 %1 个工序及其步骤与衔接规则？编号将重新分配，同名工种保留本工程颜色。不会导入任务或现场记录。")
        .arg(preview.size()),QMessageBox::Ok|QMessageBox::Cancel,parent);
    auto draft=doc;
    if(!checked(parent,draft.applyChanges(rev,changes,"复制工序库")))return;
    previewDiff(prompt,doc.bytes(),draft.bytes(),preview);
    if(prompt.exec()==QMessageBox::Ok)acceptPreview(parent,doc,std::move(draft));
}

void showInstances(QWidget *parent,ProjectDocument &doc,QString key,QString id){
    QDialog dialog(parent);
    dialog.setWindowTitle("已应用的任务 · "+id);
    auto *layout=new QVBoxLayout(&dialog);
    auto *tree=new QTreeWidget;
    tree->setHeaderLabels({"编号","任务","父级","实例","继承步骤"});
    layout->addWidget(tree);
    for(const auto &r:doc.records())if((r.at.section=="TASKS" || r.at.section=="EVENTS") && value(r,key)==id)
        new QTreeWidgetItem(tree,{r.at.entity,value(r,"name"),value(r,"parent"),value(r,"instance"),value(r,"step")});
    tree->setColumnWidth(1,260);
    layout->addWidget(new QLabel("实例字段在创建时复制，修改模板关系会重新编译现有实例的继承关系。"));
    dialog.resize(760,480);
    dialog.exec();
}

void forms::removeTemplate(QDialog &dialog,ProjectDocument &doc,const Record &r){
    auto section=r.at.section;
    auto rev=doc.revision();
    if(section=="ROUTES"){
        auto changes=doc.detachRoute(r.at.entity.toInt());
        QStringList details;
        for(const auto &change:changes)
            details<<(change.after?"解除引用 ":"删除 ")+change.before->at.section+" "+change.before->at.entity;
        QMessageBox prompt(QMessageBox::Warning,"删除路线",
            "删除路线和步骤，并清除相关备用路线及物流任务上的路线引用？保留现有任务、实绩、通道和显式运输关系。",
            QMessageBox::Yes|QMessageBox::Cancel,&dialog);
        prompt.setDefaultButton(QMessageBox::Cancel);
        auto draft=doc;
        if(!checked(&dialog,draft.applyChanges(rev,changes,"解除路线引用")))return;
        previewDiff(prompt,doc.bytes(),draft.bytes(),details);
        if(prompt.exec()==QMessageBox::Yes)acceptPreview(&dialog,doc,std::move(draft));
        return;
    }
    if(section=="PROCESSES"){
        const int processId=r.at.entity.toInt();
        auto keepPlan=doc.planDetachProcess(processId,true);
        auto dropPlan=doc.planDetachProcess(processId,false);
        QStringList details;
        details<<"解除引用与删除记录："<<(keepPlan.removedRecords.isEmpty()?QStringList{"（无）"}:keepPlan.removedRecords);
        if(!keepPlan.solidifiedEdges.isEmpty()){
            details<<"将固化为显式 FS 关系的原有效约束：";
            details<<keepPlan.solidifiedEdges;
        }
        if(!keepPlan.disappearedEdges.isEmpty()){
            details<<"同时删除派生约束时将消失的有效约束：";
            details<<keepPlan.disappearedEdges;
        }
        if(!keepPlan.affectedTasks.isEmpty()){
            details<<"受影响任务：";
            details<<keepPlan.affectedTasks;
        }
        QMessageBox choice(QMessageBox::Warning,"删除工序",
            QString("删除工序 %1 及所属步骤和关系规则，并解除任务上的模板引用。\n"
                    "默认“解除继承，保留施工逻辑”会将即将消失的生成关系固化为显式 FS；"
                    "“同时删除派生约束”是破坏性操作。").arg(value(r,"name")),
            QMessageBox::NoButton,&dialog);
        auto *keepButton=choice.addButton("解除继承，保留施工逻辑",QMessageBox::AcceptRole);
        auto *dropButton=choice.addButton("同时删除派生约束",QMessageBox::DestructiveRole);
        auto *cancelButton=choice.addButton("取消",QMessageBox::RejectRole);
        choice.setDefaultButton(cancelButton);
        auto keep=doc;
        auto keepErrors=keep.applyChanges(rev,keepPlan.changes,"解除工序继承并保留关系");
        if(keepErrors.isEmpty())previewDiff(choice,doc.bytes(),keep.bytes(),details);
        else choice.setDetailedText(details.join("\n"));
        choice.exec();
        if(choice.clickedButton()==keepButton){
            if(!keepPlan.diagnostics.isEmpty()){
                QMessageBox::warning(&dialog,"无法保留施工逻辑",keepPlan.diagnostics.first().message);
                return;
            }
            if(checked(&dialog,keepErrors))acceptPreview(&dialog,doc,std::move(keep));
            return;
        }
        if(choice.clickedButton()==dropButton){
            QStringList lost=dropPlan.disappearedEdges;
            QStringList affected=dropPlan.affectedTasks;
            if(!dropPlan.diagnostics.isEmpty()){
                QMessageBox::warning(&dialog,"删除工序",dropPlan.diagnostics.first().message);
                return;
            }
            QMessageBox confirm(QMessageBox::Warning,"确认删除派生约束",
                QString("将删除工序 %1 及其派生约束，且不会把它们固化为显式关系。\n"
                        "请确认以下有效约束和受影响任务。").arg(value(r,"name")),
                QMessageBox::NoButton,&dialog);
            auto *confirmButton=confirm.addButton("确认删除派生约束",QMessageBox::DestructiveRole);
            auto *confirmCancel=confirm.addButton("取消",QMessageBox::RejectRole);
            confirm.setDefaultButton(confirmCancel);
            QStringList text;
            text<<"将消失的有效约束："<<(lost.isEmpty()?QStringList{"（无）"}:lost);
            text<<"受影响任务："<<(affected.isEmpty()?QStringList{"（无）"}:affected);
            auto drop=doc;
            if(!checked(&dialog,drop.applyChanges(rev,dropPlan.changes,"解除工序继承并移除派生关系")))return;
            previewDiff(confirm,doc.bytes(),drop.bytes(),text);
            confirm.exec();
            if(confirm.clickedButton()==confirmButton)acceptPreview(&dialog,doc,std::move(drop));
            return;
        }
        return;
    }
}

QString materialUsageDialog(QWidget *parent,const ProjectDocument &doc,const Record &material){
    const auto input=doc.snapshot();
    if(!input)return {};
    QDialog query(parent);
    query.setWindowTitle(material.at.entity+" · "+value(material,"name")+" · 需求与实耗");
    query.resize(840,460);
    auto *layout=new QVBoxLayout(&query);
    auto *search=new QLineEdit;
    search->setPlaceholderText("搜索任务编号或名称");
    layout->addWidget(search);
    auto *cutoff=new QDateTimeEdit;
    cutoff->setTimeZone(QTimeZone::UTC);
    cutoff->setCalendarPopup(true);
    cutoff->setDisplayFormat("yyyy-MM-dd HH:mm:ss.zzz");
    auto boundary=civil(input->options.statusDate,input->model.calendar.sessions.first().first);
    auto *filter=new QCheckBox("实耗截至（工程时钟）");
    filter->setChecked(boundary.isValid());
    if(boundary.isValid())cutoff->setMaximumDateTime(boundary);
    cutoff->setDateTime(boundary.isValid()?boundary:input->model.projectStart);
    cutoff->setEnabled(filter->isChecked());
    auto *dates=new QHBoxLayout;
    dates->addWidget(filter);dates->addWidget(cutoff);dates->addStretch();
    layout->addLayout(dates);
    auto *table=new QTreeWidget;
    table->setObjectName("materialUsage");
    table->setRootIsDecorated(false);
    table->setHeaderLabels({"任务编号","任务名称","单位","计划需求","实际消耗","计划－实耗"});
    layout->addWidget(table);
    auto *note=new QLabel;
    layout->addWidget(note);
    auto *go=new QPushButton("返回并定位任务");
    layout->addWidget(go);
    QMap<int,QString> names;
    for(const auto &task:input->model.tasks)names[task.id]=task.name;
    const int id=material.at.entity.mid(1).toInt();
    auto refresh=[&]{
        struct Totals {std::optional<double> plan,used;};
        QMap<QPair<int,QString>,Totals> totals;
        table->clear();
        for(const auto &entry:input->model.site.stock){
            if(entry.materialId!=id || (entry.kind!=StockKind::Consumed && entry.kind!=StockKind::Demand))continue;
            auto &row=totals[{entry.taskId,entry.unit}];
            if(entry.kind==StockKind::Consumed && filter->isChecked() && entry.time>cutoff->dateTime())continue;
            auto &amount=entry.kind==StockKind::Demand?row.plan:row.used;
            amount=amount.value_or(0)+entry.quantity;
        }
        auto number=[](std::optional<double> v){return v?QString::number(*v,'g',12):QStringLiteral("—");};
        for(auto [key,row]:totals.asKeyValueRange()){
            const QString task="T"+QString::number(key.first),name=names.value(key.first);
            if(!(task+" "+name).contains(search->text().trimmed(),Qt::CaseInsensitive))continue;
            std::optional<double> delta;
            if(row.plan && row.used)delta=*row.plan-*row.used;
            new QTreeWidgetItem(table,{task,name,key.second,number(row.plan),number(row.used),number(delta)});
        }
        note->setText(table->topLevelItemCount()?"按任务和单位合计。— 表示未记录或无法比较，负差额表示超耗。":"没有匹配的任务记录");
        table->resizeColumnToContents(1);
    };
    QString target;
    QObject::connect(filter,&QCheckBox::toggled,cutoff,&QWidget::setEnabled);
    QObject::connect(filter,&QCheckBox::toggled,&query,refresh);
    QObject::connect(cutoff,&QDateTimeEdit::dateTimeChanged,&query,refresh);
    QObject::connect(search,&QLineEdit::textChanged,&query,refresh);
    QObject::connect(table,&QTreeWidget::itemDoubleClicked,go,&QPushButton::click);
    QObject::connect(go,&QPushButton::clicked,&query,[&]{
        if(auto *item=table->currentItem()){target=item->text(0);query.accept();}
    });
    refresh();
    query.exec();
    return target;
}
namespace {
class ManagedDialog final:public QDialog {
public:
    explicit ManagedDialog(QWidget *parent):QDialog(parent){}
    std::function<bool()> confirmClose;
protected:
    void closeEvent(QCloseEvent *event) override{
        if(confirmClose && !confirmClose()){event->ignore();return;}
        QDialog::closeEvent(event);
    }
};
}
QString manage(QWidget *parent,ProjectDocument &doc,QString section,QString selected,int focusLine,std::function<void(Record)> locate,QString taskKey,const BusinessContext &context){
    if(!doc.snapshot())return {};
    if(selected=="+"){editBusiness(parent,doc,section,{},nullptr,{},false,false,false,context);return {};}
    if(!selected.isEmpty()){
        for(const auto &r:doc.records())if(r.at.section==section && r.at.entity==selected){
            editBusiness(parent,doc,section,r,nullptr,{},false,false,false,context);
            return {};
        }
        return {};
    }
    QString target;
    ManagedDialog dialog(parent);
    const auto startRevision=doc.revision();
    auto confirmClose=[&]()->bool{
        const auto commits=doc.revision()-startRevision;
        if(commits==0)return true;
        QMessageBox box(QMessageBox::Question,"关闭管理页",
            QString("本窗口已向内存工程提交 %1 项修改。关闭管理页不会撤销这些修改，可用主窗口“撤销”回退最近事务。").arg(commits),
            QMessageBox::NoButton,&dialog);
        auto *close=box.addButton("关闭并保留",QMessageBox::AcceptRole);
        auto *stay=box.addButton("继续编辑",QMessageBox::RejectRole);
        box.setDefaultButton(stay);
        box.exec();
        return box.clickedButton()==close;
    };
    dialog.confirmClose=confirmClose;
    dialog.setWindowTitle(titles.value(section)+(taskKey.isEmpty()?QString():" · "+taskKey));
    auto *layout=new QVBoxLayout(&dialog);
    auto *filter=new QLineEdit;
    filter->setPlaceholderText("搜索名称、编号或属性");
    layout->addWidget(filter);
    auto *category=new QComboBox;
    if(section=="RESOURCES"){
        category->addItem("全部资源",QString());
        for(auto key:{"crew","equipment","inspector","access","workface","resource"})
            category->addItem(displayValue(key),key);
        layout->addWidget(category);
    }else{category->setParent(&dialog);category->hide();}
    auto *list=new QTreeWidget;
    list->setRootIsDecorated(false);
    list->setAlternatingRowColors(true);
    list->setSelectionBehavior(QAbstractItemView::SelectRows);
    static const QMap<QString,QStringList> headers{
        {"TRADES",{"工种","颜色","排序"}},
        {"RESOURCES",{"编号","名称","类别","容量","班组技能","启用","作业面","备注"}},
        {"DEPENDENCIES",{"前置任务","后继任务","来源","类别","间隔天数","日历"}},
        {"PROCESSES",{"编号","工序","默认工种","生产率","单位","效率","备注"}},
        {"WORK_STEPS",{"编号","步骤","工序","角色","类型","工种","分钟","顺序"}},
        {"PROCESS_LINKS",{"编号","前置工序","后继工序","间隔天数","日历","类别"}},
        {"STEP_LINKS",{"编号","前置步骤","后继步骤","间隔天数","日历","类别"}},
        {"PATH_NODES",{"编号","节点","类型","备注"}},
        {"PATH_SEGMENTS",{"编号","路段","起点","终点","方向","通道","分钟","备注"}},
        {"ROUTES",{"编号","路线","默认工种","备用路线","备注"}},
        {"ROUTE_STEPS",{"编号","路线","顺序","路段","反向","分钟","需求量"}},
        {"MATERIALS",{"编号","材料","单位","期初库存","期初时刻"}},
        {"ACTUALS",{"任务","状态","实际开始","实际完成","复工","完成量","剩余分钟","班组"}},
        {"ACTUAL_WORK",{"任务","实际开始","实际结束"}},
        {"ACTUAL_OCCUPANCY",{"任务","资源","实际开始","实际结束","占用量"}},
        {"REQUIREMENTS",{"任务","资源","数量","阶段","阶段分钟","释放事件"}},
        {"DELIVERIES",{"材料","数量","单位","状态","时刻","来源事件"}},
        {"MATERIAL_DEMANDS",{"任务","材料","数量","单位"}},
        {"ACTUAL_CONSUMPTION",{"任务","材料","数量","单位","实际时间"}},
        {"SPACE_STATE",{"空间","属性","状态","确认时刻"}},
        {"SPACE_EFFECTS",{"任务","空间","完成效果","状态"}},
        {"SPACE_CONDITIONS",{"任务","空间","前提","状态"}}
    };
    list->setHeaderLabels(headers.value(section));
    layout->addWidget(list);
    auto *actions=new QHBoxLayout;
    layout->addLayout(actions);
    if(section=="DEPENDENCIES" && taskKey.isEmpty())list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    Document entries;
    quint64 rev=0;
    auto reload=[&]{
        rev=doc.revision();
        auto previous=list->currentItem()?list->currentItem()->data(0,Qt::UserRole).toInt():0;
        entries.clear();
        list->clear();
        QMap<QString,QString> names;
        QMap<QString,QMap<QString,QString>> library;
        for(const auto &r:doc.records())if(r.fields.contains("name") && !r.at.entity.isEmpty()){
            auto label=r.at.entity+" "+value(r,"name");
            if(r.at.entity.front().isLetter())names[r.at.entity]=label;
            else library[r.at.section][r.at.entity]=label;
        }
        auto append=[&](QStringList cells,const Record *record){
            if(!cells.join(" ").contains(filter->text(),Qt::CaseInsensitive))return;
            auto *item=new QTreeWidgetItem(list,cells);
            if(!record){
                item->setFlags(Qt::ItemIsEnabled);
                item->setToolTip(2,"请从全部排程约束定位并编辑来源规则");
                return;
            }
            if(section=="TRADES")item->setForeground(0,QColor(value(*record,"color")));
            item->setData(0,Qt::UserRole,record->at.line);
            if(previous==record->at.line)list->setCurrentItem(item);
            if(focusLine && focusLine==record->at.line)list->setCurrentItem(item);
            entries.append(*record);
        };
        for(const auto &r:doc.records())if(r.at.section==section){
            if(!taskKey.isEmpty() && value(r,"@id")!=taskKey && value(r,"@to")!=taskKey &&
               value(r,"@material")!=taskKey)continue;
            auto get=[&](QString key,QString fallback={}){
                return r.fields.contains(key)?value(r,key):fallback;
            };
            auto ref=[&](QString key,QString table={}){
                auto v=get(key);
                return table.isEmpty()?names.value(v,v):library.value(table).value(v,v);
            };
            auto id=r.at.entity,name=get("name"),trade=get("trade","杂工");
            auto task=ref("@id");
            auto resource=ref("@resource");
            QStringList cells;
            if(section=="TRADES")cells={name,get("color"),get("sort_order","0")};
            else if(section=="RESOURCES"){
                if(category->currentIndex() && category->currentData().toString()!=get("type"))continue;
                cells={id,name,displayValue(get("type")),get("capacity","1"),get("skills"),displayValue(get("enabled","true")),
                    displayValue(get("type")=="workface"?"true":get("is_workface","false")),get("notes")};
            }else if(section=="DEPENDENCIES")
                cells={task,ref("@to"),displayValue(get("source","manual")),displayValue(get("category","process")),
                       get("lag_days","0"),displayValue(get("calendar","calendar_day"))};
            else if(section=="PROCESSES")cells={id,name,trade,get("productivity"),get("unit"),get("efficiency"),get("notes")};
            else if(section=="WORK_STEPS")cells={id,name,ref("process","PROCESSES"),displayValue(get("role","execution")),
                displayValue(get("type","work")),trade,get("duration_minutes","480"),get("sort_order","0")};
            else if(section.endsWith("_LINKS")){
                auto table=section=="STEP_LINKS"?"WORK_STEPS":"PROCESSES";
                cells={id,ref("from",table),ref("to",table),get("lag_days","0"),displayValue(get("calendar","calendar_day")),displayValue(get("category","process"))};
            }else if(section=="PATH_NODES")cells={id,name,displayValue(get("type","junction")),get("notes")};
            else if(section=="PATH_SEGMENTS")cells={id,name,ref("from","PATH_NODES"),ref("to","PATH_NODES"),
                displayValue(get("direction","two_way")),ref("resource"),get("travel_minutes","10"),get("notes")};
            else if(section=="ROUTES")cells={id,name,trade,ref("alternative","ROUTES"),get("notes")};
            else if(section=="ROUTE_STEPS")cells={id,ref("route","ROUTES"),get("sort_order","0"),ref("segment","PATH_SEGMENTS"),
                displayValue(get("reverse","false")),get("duration_minutes"),get("demand","1")};
            else if(section=="MATERIALS")cells={id,name,get("unit"),get("opening","0"),get("opening_at")};
            else if(section=="ACTUALS")cells={task,displayValue(get("status")),get("start"),get("finish"),get("resume"),get("completed"),get("remaining_minutes"),ref("crew")};
            else if(section=="ACTUAL_WORK")cells={task,get("start"),get("finish")};
            else if(section=="ACTUAL_OCCUPANCY")cells={task,resource,get("start"),get("finish"),get("demand","1")};
            else if(section=="REQUIREMENTS")cells={task,resource,get("demand","1"),displayValue(get("occupancy","full")),get("phase_minutes"),ref("release")};
            else if(section=="DELIVERIES")cells={task,get("quantity"),get("unit"),displayValue(get("status")),get("time"),ref("source")};
            else if(section.startsWith("SPACE_")){
                for(auto key:{"handed_over","accessible","restricted","protected","closed","accepted"})if(r.fields.contains(key)){
                    if(section=="SPACE_STATE")cells={task,displayValue(key),displayValue(get(key)),get("at")};
                    else cells={task,resource,displayValue(key),displayValue(get(key))};
                }
            }else{
                cells={task,ref("@material"),get("quantity"),get("unit")};
                if(section=="ACTUAL_CONSUMPTION")cells<<get("time");
            }
            append(cells,&r);
        }
        if(section=="DEPENDENCIES"){
            auto input=doc.snapshot();
            QMap<int,QString> tasks,keys;
            for(const auto &a:input->model.tasks){keys[a.id]=activityId(a);tasks[a.id]=names.value(keys[a.id]);}
            for(const auto &d:input->model.dependencies)if((d.templateRelationId || d.workTemplateStepRelationId) &&
                (taskKey.isEmpty() || taskKey==keys[d.predecessor] || taskKey==keys[d.successor]))
                append({tasks[d.predecessor],tasks[d.successor],d.templateRelationId?"工序继承":"步骤继承",
                        displayValue(d.category),QString::number(d.lagDays),displayValue(token(d.calendar))},nullptr);
        }
        for(int col=0;col<list->columnCount();++col){
            list->resizeColumnToContents(col);
            list->setColumnWidth(col,std::clamp(list->columnWidth(col),85,280));
        }
    };
    QObject::connect(category,&QComboBox::currentIndexChanged,&dialog,reload);
    auto button=[&](QString title,auto operation){
        auto *b=new QPushButton(title);
        actions->addWidget(b);
        b->setEnabled(title!="编辑" && title!="删除" && title!="实例查询" && title!="资源日历");
        if(!b->isEnabled())QObject::connect(list,&QTreeWidget::itemSelectionChanged,b,[=]{
            auto count=list->selectedItems().size();
            b->setEnabled(count==1 || (count>1 && title=="删除"));
        });
        QObject::connect(b,&QPushButton::clicked,&dialog,[&,operation,title]{
            if(focusLine && title!="定位 PFL 源码")return;
            if(rev!=doc.revision()){reload();return;}
            auto index=list->indexOfTopLevelItem(list->currentItem());
            operation(index<entries.size()?index:-1);
            reload();
        });
        return b;
    };
    if(section=="DEPENDENCIES" && !taskKey.isEmpty()){
        button("添加前置任务",[&](int){editBusiness(&dialog,doc,section,{},nullptr,taskKey,true,false,false,context);});
        button("添加后置任务",[&](int){editBusiness(&dialog,doc,section,{},nullptr,taskKey,false,false,false,context);});
    }else button("新增",[&](int){editBusiness(&dialog,doc,section,{},nullptr,taskKey,false,false,false,context);});
    if(taskKey.isEmpty() && (section.startsWith("ACTUAL") || section.startsWith("SPACE_") ||
       section=="MATERIAL_DEMANDS" || section=="DELIVERIES" || section=="REQUIREMENTS"))
        button("批量新增",[&](int){batchSite(&dialog,doc,section,context);});
    if(section=="DEPENDENCIES" && taskKey.isEmpty()){
        button("作业面串联",[&](int){sequenceDialog(&dialog,doc);})->setObjectName("addWorkfaceSequence");
        button("一对多",[&](int){batchLinks(&dialog,doc,false);});
        button("多对一",[&](int){batchLinks(&dialog,doc,true);});
    }
    if(section=="PROCESSES")button("从 PFL 复制",[&](int){importProcesses(&dialog,doc);});
    if(section=="PROCESSES" || section=="ROUTES" || section=="WORK_STEPS")
        button("实例查询",[&](int i){
            if(i>=0)showInstances(&dialog,doc,section=="PROCESSES"?"process":section=="ROUTES"?"route":"step",entries[i].at.entity);
        });
    if(section=="DELIVERIES")button("转为实收",[&](int i){
        if(i<0 || list->selectedItems().size()!=1 || value(entries[i],"status")!="expected"){
            QMessageBox::information(&dialog,"转为实收","请选中一条预计到货记录。");return;
        }
        editBusiness(&dialog,doc,section,entries[i],nullptr,taskKey,false,false,true,context);
    })->setObjectName("receiveDelivery");
    auto *edit=button("编辑",[&](int i){if(i>=0 && list->selectedItems().size()==1)editBusiness(&dialog,doc,section,entries[i],nullptr,taskKey,false,false,false,context);});
    QObject::connect(list,&QTreeWidget::itemDoubleClicked,edit,&QPushButton::click);
    if(section=="RESOURCES")button("资源日历",[&](int i){if(i>=0)calendarEditor(&dialog,doc,entries[i].at.entity);});
    if(section=="MATERIALS"){
        button("到货记录",[&](int i){
            if(i<0)return;
            auto key=entries[i].at.entity;
            manage(&dialog,doc,"DELIVERIES",{},0,{},key,context);
            reload();
        });
        button("需求与实耗",[&](int i){
            if(i<0)return;
            target=materialUsageDialog(&dialog,doc,entries[i]);
            if(!target.isEmpty() && doc.revision()==rev)dialog.accept();
            else target.clear();
        });
    }
    button("删除",[&](int i){
        if(i<0)return;
        if(section=="DEPENDENCIES" && list->selectedItems().size()>1){
            QVector<Change> changes;
            for(auto *item:list->selectedItems())changes.append(Change{entries[list->indexOfTopLevelItem(item)],{}});
            if(QMessageBox::question(&dialog,"批量删除",QString("删除 %1 条显式关系？").arg(changes.size()))==QMessageBox::Yes)
                checked(&dialog,doc.applyChanges(rev,changes));
            return;
        }
        auto r=entries[i];
        if(!taskKey.isEmpty() && value(r,"@id")!=taskKey && value(r,"@material")!=taskKey &&
           (section!="DEPENDENCIES" || value(r,"@to")!=taskKey))return;
        if(section=="ROUTES" || section=="PROCESSES"){removeTemplate(dialog,doc,r);return;}
        const auto refs=section=="RESOURCES"?resourceReferences(doc,r.at.entity):QStringList{};
        if(!refs.empty()){QMessageBox::information(&dialog,"请先处理资源引用",refs.join("\n"));return;}
        if(section=="ACTUALS" || section=="ACTUAL_WORK" || section=="ACTUAL_OCCUPANCY"){
            submitRecords(&dialog,doc,rev,{{r,{}}});return;
        }
        if(QMessageBox::question(&dialog,"删除确认","删除"+titles.value(section)+" "+r.at.entity+" "+value(r,"name")+"？")!=QMessageBox::Yes)return;
        checked(&dialog,section=="TRADES"?doc.changeTrade(rev,value(r,"name"),{},{},0):doc.applyChanges(rev,{{r,{}}}));
    });
    if(focusLine){
        QObject::disconnect(list,&QTreeWidget::itemDoubleClicked,edit,&QPushButton::click);
        for(int i=0;i<actions->count();++i)actions->itemAt(i)->widget()->hide();
    }
    if(locate)button("定位 PFL 源码",[&](int i){
        if(i<0){QMessageBox::information(&dialog,"定位","请选择显式记录。派生关系由规则生成。");return;}
        locate(entries[i]);dialog.accept();
    });
    auto *close=new QPushButton("关闭");
    layout->addWidget(new QLabel("确认的编辑已保留在内存中。请在主窗口保存工程。"));
    actions->addWidget(close);
    QObject::connect(close,&QPushButton::clicked,&dialog,[&]{if(confirmClose())dialog.accept();});
    QObject::connect(filter,&QLineEdit::textChanged,&dialog,reload);
    reload();
    dialog.resize(820,510);
    dialog.exec();
    return target;
}

}
