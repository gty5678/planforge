#include "pfl_form_p.h"
#include "pfl_tools.h"
#include "pfl_solver_process.h"
#include <QPlainTextEdit>
#include <QProgressDialog>

namespace pf::ui {
using namespace forms;
void forms::shareEquipment(QWidget *parent,ProjectDocument &doc,int current){
    const auto input=doc.snapshot();
    if(!input)return;
    auto draft=doc;
    const QString title="共用设备或作业面";
    Form form(parent,title);
    auto *resource=new QComboBox;
    auto *name=new QLineEdit;
    auto *demand=new QLineEdit("1");
    auto *list=new QListWidget;
    auto *calendar=new QPushButton("资源日历与例外…");
    auto *remove=new QCheckBox("解除所选任务的这项绑定");
    auto *overwrite=new QCheckBox("将参数冲突的绑定也改为指定数量、仅生产时段占用");
    auto *settings=new QPushButton("设置数量和可用日期…");
    QSet<int> parents;
    for(const auto &a:input->model.tasks)if(a.parentId)parents.insert(*a.parentId);
    for(const auto &a:input->model.tasks)if(!parents.contains(a.id) && a.type!=ActivityType::Milestone){
        auto *item=new QListWidgetItem(activityId(a)+" "+a.name,list);
        item->setData(Qt::UserRole,activityId(a));
        item->setCheckState(a.id==current?Qt::Checked:Qt::Unchecked);
    }
    QMap<QPair<QString,QString>,Record> existing;
    for(const auto &r:doc.records()){
        if(r.at.section=="RESOURCES" && QStringList{"equipment","workface","resource"}.contains(value(r,"type")))
            resource->addItem(r.at.entity+" "+value(r,"name")+" · 容量 "+(r.fields.contains("capacity")?value(r,"capacity"):QString("1")),r.at.entity);
        if(r.at.section=="REQUIREMENTS")existing.insert({r.at.entity,value(r,"@resource")},r);
    }
    resource->addItem("新建设备（容量 1）",QString());
    auto refresh=[=]{
        bool create=resource->currentData().toString().isEmpty();
        name->setEnabled(create);settings->setEnabled(!create);calendar->setEnabled(!create);remove->setEnabled(!create);
        if(create)remove->setChecked(false);
    };
    QObject::connect(resource,&QComboBox::currentIndexChanged,&form,refresh);
    QObject::connect(settings,&QPushButton::clicked,&form,[&]{
        form.reject();
        manage(parent,doc,"RESOURCES",resource->currentData().toString());
    });
    refresh();
    form.row("任务",list);form.row("资源",resource);form.row("新设备名称",name);
    form.row("单任务需求",demand);form.row("",new QLabel("仅生产时段占用，休息时释放。资源日历可设置例外。"));
    QObject::connect(calendar,&QPushButton::clicked,&form,[&]{
        form.reject();
        calendarEditor(parent,doc,resource->currentData().toString());
    });
    form.row("",settings);form.row("",calendar);form.row("",remove);form.row("",overwrite);
    if(!form.submit())return;
    if(!remove->isChecked() && !(demand->text().toDouble()>0)){
        QMessageBox::warning(parent,title,"需求必须为正数");return;
    }
    QString id=resource->currentData().toString();
    QVector<Change> changes;
    QStringList notes;
    if(id.isEmpty()){
        if(name->text().trimmed().isEmpty()){QMessageBox::warning(parent,title,"请填写设备名称");return;}
        id="E"+QString::number(draft.nextId("RESOURCES"));
        Record r;r.at.section="RESOURCES";put(r,"@id",id);put(r,"type","equipment");
        put(r,"name",name->text().trimmed(),true);put(r,"capacity","1");
        changes.append(Change{{},r});
    }
    bool selected=false;
    for(int i=0;i<list->count();++i){
        auto *item=list->item(i);
        if(item->checkState()!=Qt::Checked)continue;
        selected=true;
        QString key=item->data(Qt::UserRole).toString();
        auto it=existing.constFind({key,id});
        if(remove->isChecked()){
            if(it!=existing.cend())changes.append(Change{*it,{}});
            notes<<key+(it==existing.cend()?" 未绑定":" 解绑");
            continue;
        }
        Record r;r.at.section="REQUIREMENTS";put(r,"@id",key);put(r,"@resource",id);
        put(r,"demand",demand->text().trimmed());put(r,"occupancy","productive");
        if(it==existing.cend()){
            notes<<key+" 新增";changes.append(Change{{},r});
        }else{
            double old=it->fields.contains("demand")?value(*it,"demand").toDouble():1;
            if(old==demand->text().toDouble() && value(*it,"occupancy")=="productive"){
                notes<<key+" 已绑定";continue;
            }
            notes<<key+(overwrite->isChecked()?" 参数冲突，替换":" 参数冲突，保留");
            if(overwrite->isChecked())changes.append(Change{*it,r});
        }
    }
    if(!selected || changes.empty()){QMessageBox::information(parent,title,notes.join("\n")+"\n没有变更");return;}
    if(!checked(parent,draft.applyChanges(draft.revision(),changes,title)))return;
    QMessageBox confirm(QMessageBox::Question,title,id+"\n"+notes.join("\n"),QMessageBox::Ok|QMessageBox::Cancel,parent);
    previewDiff(confirm,doc.bytes(),draft.bytes());
    confirm.setDefaultButton(QMessageBox::Cancel);
    if(confirm.exec()==QMessageBox::Ok)acceptPreview(parent,doc,std::move(draft));
}
void forms::refineTask(QWidget *parent,ProjectDocument &doc,int id){
    auto draft=doc;
    const auto input=draft.snapshot();
    if(!input)return;
    const QString title="细化普通任务";
    Form form(parent,title);
    auto *parts=new QPlainTextEdit;
    auto *serial=new QCheckBox("按序执行（不勾选则并行）");
    int original=0;
    for(const auto &a:input->model.tasks)if(a.id==id)original=a.durationMinutes;
    QStringList keys;
    for(const auto &r:doc.records())if(r.at.section=="REQUIREMENTS" && r.at.entity=="T"+QString::number(id))
        keys<<value(r,"@resource");
    form.row("原工期",new QLabel(QString::number(original)+" 分钟"));
    form.row("待分配资源",new QLabel(keys.join("、")));
    form.row("",new QLabel("每行填写名称、分钟数和可选资源编号，用英文逗号分隔。"));
    parts->setPlaceholderText("准备,240,E1\n安装,240");
    form.row("子任务",parts);form.row("",serial);
    if(!form.submit())return;
    QVector<ProjectDocument::Part> rows;
    qint64 total=0;
    for(auto line:parts->toPlainText().split('\n',Qt::SkipEmptyParts)){
        auto fields=line.split(',');
        ProjectDocument::Part part{fields.value(0).trimmed(),fields.value(1).toInt()};
        for(int i=2;i<fields.size();++i)part.resources.insert(fields[i].trimmed());
        total+=part.minutes;rows<<part;
    }
    if(!checked(parent,draft.refine(id,rows,serial->isChecked())))return;
    QString span="尚无可用排程";
    QProgressDialog progress("正在重算汇总跨度…","取消",0,0,parent);
    progress.setWindowModality(Qt::WindowModal);
    bool done=false;
    SolverProcess process;
    process.submit({{},0,draft.revision(),draft.bytes(),*draft.snapshot(),{}},
        [&](const auto &,const ScheduleResult &result,const auto &,QString error){
            if(error.isEmpty() && result.dates.contains(id)){
                auto dates=result.dates.value(id);
                span=dates.start.toString("yyyy-MM-dd HH:mm")+" → "+dates.finish.toString("yyyy-MM-dd HH:mm");
            }else if(!error.isEmpty())span=error;
            done=true;progress.accept();
        });
    if(!done && progress.exec()!=QDialog::Accepted)return;
    QMessageBox confirm(QMessageBox::Question,title,
        QString("T%1 保留原工期参考 %2 分钟，子项合计 %3 分钟。\n重算汇总跨度 %4\n子项继承班组、工种、日历及其他任务设置。资源按填写分配，外部关系移到子项。")
        .arg(id).arg(original).arg(total).arg(span),QMessageBox::Ok|QMessageBox::Cancel,parent);
    previewDiff(confirm,doc.bytes(),draft.bytes());
    confirm.setDefaultButton(QMessageBox::Cancel);
    if(confirm.exec()==QMessageBox::Ok)acceptPreview(parent,doc,std::move(draft));
}
void forms::orderedLinks(QWidget *parent,ProjectDocument &doc,const QVector<int> &visible,bool remove){
    const auto input=doc.snapshot();
    if(!input)return;
    auto draft=doc;
    const auto revision=doc.revision();
    const QString title=remove?"取消串联":"按顺序串联";
    Form selection(parent,title);
    auto *list=new QListWidget;
    list->setMinimumHeight(300);
    list->setDragDropMode(QAbstractItemView::InternalMove);
    QSet<int> parents;
    QMap<int,QString> names;
    for(const auto &task:input->model.tasks){
        if(task.parentId)parents.insert(*task.parentId);
        names[task.id]=activityId(task)+" "+task.name;
    }
    for(int id:visible)if(names.contains(id) && !parents.contains(id)){
        auto *item=new QListWidgetItem(names[id],list);
        item->setData(Qt::UserRole,id);
        item->setFlags(item->flags() & ~Qt::ItemIsDropEnabled);
        item->setCheckState(Qt::Unchecked);
    }
    selection.row("",new QLabel(remove?"勾选范围，下一步逐条确认手工关系。":"勾选任务，可拖动调整顺序。相邻任务添加零间隔 FS，已有关系保持原样。"));
    selection.row("可见末级任务",list);
    if(!selection.submit())return;
    QVector<int> ids;
    for(int i=0;i<list->count();++i)if(list->item(i)->checkState()==Qt::Checked)
        ids<<list->item(i)->data(Qt::UserRole).toInt();
    if(ids.size()<2){QMessageBox::information(parent,title,"请至少勾选两个任务。");return;}
    QStringList notes;
    if(!remove){
        if(!checked(parent,draft.chainTasks(revision,ids)))return;
    }else{
        Form edges(parent,title);
        auto *choices=new QListWidget;
        choices->setMinimumHeight(240);
        QSet<QString> selected;
        for(const auto &task:input->model.tasks)if(ids.contains(task.id))selected.insert(activityId(task));
        QVector<Record> manual;
        for(const auto &r:draft.records()){
            if(r.at.section!="DEPENDENCIES" || value(r,"source")!="manual")continue;
            if(!selected.contains(value(r,"@id")) || !selected.contains(value(r,"@to")))continue;
            QStringList detail{value(r,"@id")+" → "+value(r,"@to")};
            for(auto [key,field]:r.fields.asKeyValueRange())if(!key.startsWith('@'))detail<<key+"="+field.value;
            manual<<r;
            auto *item=new QListWidgetItem(detail.join("  "),choices);
            item->setCheckState(Qt::Unchecked);
        }
        if(manual.empty()){QMessageBox::information(parent,title,"范围内没有显式标记 source=manual 的关系。");return;}
        edges.row("勾选要删除的关系",choices);
        if(!edges.submit())return;
        QVector<Change> changes;
        for(int i=0;i<manual.size();++i)if(choices->item(i)->checkState()==Qt::Checked)
            changes.append(Change{manual[i],{}});
        if(changes.empty() || !checked(parent,draft.applyChanges(revision,changes,title)))return;
        const auto after=draft.snapshot();
        QMap<int,QString> keys;
        for(const auto &task:after->model.tasks)keys[task.id]=activityId(task);
        QMap<QString,QSet<QString>> graph;
        for(const auto &edge:after->model.dependencies)graph[keys[edge.predecessor]].insert(keys[edge.successor]);
        for(const auto &change:changes){
            const auto from=value(*change.before,"@id"),to=value(*change.before,"@to");
            QStringList pending{from};
            QSet<QString> seen;
            while(!pending.empty()){
                auto key=pending.takeLast();
                if(seen.contains(key))continue;
                seen.insert(key);
                for(const auto &next:graph.value(key))pending<<next;
            }
            if(seen.contains(to))notes<<from+" → "+to+" 仍有间接或派生关系";
        }
    }
    if(draft.revision()==revision){QMessageBox::information(parent,title,"相邻任务已有关系，无需修改。");return;}
    QMessageBox confirm(QMessageBox::Question,title,notes.join("\n")+"\n应用这些关系变更？",QMessageBox::Ok|QMessageBox::Cancel,parent);
    previewDiff(confirm,doc.bytes(),draft.bytes());
    confirm.setDefaultButton(QMessageBox::Cancel);
    if(confirm.exec()==QMessageBox::Ok)acceptPreview(parent,doc,std::move(draft));
}
void forms::batchLinks(QWidget *parent,ProjectDocument &doc,bool reverse){
    auto input=doc.snapshot();
    if(!input)return;
    auto rev=doc.revision();
    auto draft=doc;
    Form f(parent,reverse?"批量选择前置":"批量选择后继");
    auto *anchor=new QComboBox;
    auto *search=new QLineEdit;
    auto *choices=new QListWidget;
    choices->setMinimumHeight(260);
    QMap<int,QString> ids;
    QSet<int> summaries;
    QMap<int,QSet<int>> graph,back;
    for(const auto &a:input->model.tasks)if(a.parentId)summaries.insert(*a.parentId);
    for(const auto &a:input->model.tasks)if(!summaries.contains(a.id)){
        ids[a.id]=activityId(a);
        anchor->addItem(ids[a.id]+" "+a.name,a.id);
    }
    for(const auto &d:input->model.dependencies){
        graph[d.predecessor].insert(d.successor);
        back[d.successor].insert(d.predecessor);
    }
    f.row(reverse?"后继":"前置",anchor);
    f.row("筛选",search);
    f.row("选择新关系",choices);
    f.row("",new QLabel("并行组允许重叠，仍受已有关系、资源和现场条件限制。"));
    auto *counts=new QLabel;
    auto *removed=new QLabel;
    removed->setWordWrap(true);
    auto *clear=new QPushButton("清空选择");
    f.row("选择统计",counts);
    f.row("",clear);
    f.row("",removed);
    auto selected=[&]{
        QSet<int> result;
        for(int i=0;i<choices->count();++i){
            auto *item=choices->item(i);
            if(item->flags().testFlag(Qt::ItemIsEnabled) && item->checkState()==Qt::Checked)
                result.insert(item->data(Qt::UserRole).toInt());
        }
        return result;
    };
    auto updateCounts=[&]{
        int total=0,hidden=0;
        for(int i=0;i<choices->count();++i){
            auto *item=choices->item(i);
            if(item->checkState()!=Qt::Checked)continue;
            ++total;
            if(item->isHidden())++hidden;
        }
        counts->setText(QString("已选 %1，筛选外 %2").arg(total).arg(hidden));
        clear->setEnabled(total>0);
    };
    auto filter=[&]{
        for(int i=0;i<choices->count();++i)
            choices->item(i)->setHidden(!choices->item(i)->text().contains(search->text(),Qt::CaseInsensitive));
        updateCounts();
    };
    auto show=[&]{
        QSignalBlocker block(choices);
        auto previous=selected();
        choices->clear();
        int fixed=anchor->currentData().toInt();
        const auto &adjacent=reverse?graph:back;
        QSet<int> cycle;
        QVector<int> pending{fixed};
        while(!pending.empty()){
            auto id=pending.takeLast();
            if(cycle.contains(id))continue;
            cycle.insert(id);
            for(int other:adjacent.value(id))pending<<other;
        }
        auto existing=(reverse?back:graph).value(fixed);
        for(int i=0;i<anchor->count();++i){
            int id=anchor->itemData(i).toInt();
            if(id==fixed)continue;
            auto *item=new QListWidgetItem(anchor->itemText(i),choices);
            item->setData(Qt::UserRole,id);
            if(existing.contains(id) || cycle.contains(id)){
                item->setText(item->text()+(cycle.contains(id)?"（成环）":"（已有）"));
                item->setFlags(Qt::NoItemFlags);
            }else item->setCheckState(previous.remove(id)?Qt::Checked:Qt::Unchecked);
        }
        QStringList discarded;
        for(int id:previous)discarded<<ids[id];
        removed->setVisible(!discarded.empty());
        removed->setText("更换端点后已移除自身、已有或成环的选择："+discarded.join("、"));
        filter();
    };
    QObject::connect(anchor,&QComboBox::currentIndexChanged,&f,show);
    QObject::connect(search,&QLineEdit::textChanged,&f,filter);
    QObject::connect(choices,&QListWidget::itemChanged,&f,updateCounts);
    QObject::connect(clear,&QPushButton::clicked,&f,[&]{
        QSignalBlocker block(choices);
        for(int i=0;i<choices->count();++i)
            if(choices->item(i)->checkState()==Qt::Checked)choices->item(i)->setCheckState(Qt::Unchecked);
        updateCounts();
    });
    show();
    Record base;
    base.at.section="DEPENDENCIES";
    put(base,"@arrow","->");
    f.line(base,"lag_days","间隔天数",false,"0");
    f.choice(base,"calendar","日历",{"calendar_day","workday"},"calendar_day");
    f.choice(base,"category","类别",{"process","material","drawing","inspection","handover","legal","logistics"},"process");
    if(!f.submit())return;
    const auto group=selected();
    QVector<Change> changes;
    QStringList endpoints;
    for(int i=0;i<choices->count();++i){
        const int id=choices->item(i)->data(Qt::UserRole).toInt();
        if(!group.contains(id))continue;
        const int fixed=anchor->currentData().toInt();
        const auto from=ids.value(reverse?id:fixed),to=ids.value(reverse?fixed:id);
        auto r=base;
        put(r,"source","manual");
        put(r,"@id",from);
        put(r,"@to",to);
        endpoints<<from+" → "+to;
        changes.append(Change{{},r});
    }
    if(changes.empty())return;
    if(!checked(parent,draft.applyChanges(rev,changes,"批量新增依赖关系")))return;
    QStringList internal;
    for(const auto &edge:input->model.dependencies)
        if(group.contains(edge.predecessor) && group.contains(edge.successor))
            internal<<ids[edge.predecessor]+" → "+ids[edge.successor];
    QString message="应用这些关系？\n"+endpoints.join("\n");
    if(!internal.empty())message+="\n保留组内已有依赖：\n"+internal.join("\n");
    QMessageBox confirm(QMessageBox::Question,"批量关系",message,QMessageBox::Ok|QMessageBox::Cancel,parent);
    previewDiff(confirm,doc.bytes(),draft.bytes());
    confirm.setDefaultButton(QMessageBox::Cancel);
    if(confirm.exec()==QMessageBox::Ok)acceptPreview(parent,doc,std::move(draft));
}
void overview(QWidget *parent,ProjectDocument &doc){
    auto input=doc.snapshot();
    if(!input)return;
    QDialog dialog(parent);
    dialog.setWindowTitle("全部排程约束 · 双击定位来源");
    auto *layout=new QVBoxLayout(&dialog);
    auto *type=new QComboBox;
    type->addItem("全部");
    auto *search=new QLineEdit;
    search->setPlaceholderText("筛选任务、资源或条件");
    auto *tree=new QTreeWidget;
    tree->setHeaderLabels({"类型","对象","约束","来源"});
    layout->addWidget(type);
    layout->addWidget(search);
    layout->addWidget(tree);
    QMap<int,QString> names;
    QMap<QString,QString> labels;
    for(const auto &a:input->model.tasks)names[a.id]=labels[activityId(a)]=activityId(a)+" "+a.name;
    auto add=[&](QString category,QString name,QString details,QString source,QString id){
        if(type->findText(category)<0)type->addItem(category);
        auto *item=new QTreeWidgetItem(tree,{category,name,details,source});
        item->setData(0,Qt::UserRole,id);
    };
    for(const auto &d:input->model.dependencies){
        auto source=d.templateRelationId?"PROCESS_LINKS":d.workTemplateStepRelationId?"STEP_LINKS":"DEPENDENCIES";
        auto rule=d.templateRelationId?d.templateRelationId:d.workTemplateStepRelationId;
        add("完成后开始",names[d.predecessor]+" → "+names[d.successor],
            d.category+" · "+QString::number(d.lagDays)+" "+token(d.calendar)+" · "+d.sourceType,
            source,rule?QString::number(*rule):QString());
    }
    for(const auto &r:doc.records()){
        const auto &s=r.at.section;
        if(s=="DEPENDENCIES" || s=="FORMAT" || s=="TRADES" || s=="PREVIOUS_PLAN")continue;
        QStringList parts;
        for(auto [key,field]:r.fields.asKeyValueRange())if(key!="@id")
            parts<<key+"="+field.value;
        add(titles.value(s,s),labels.value(r.at.entity,r.at.entity),parts.join("   "),s,r.at.entity);
    }
    tree->setColumnWidth(0,150);
    tree->setColumnWidth(1,270);
    tree->setColumnWidth(2,510);
    auto filter=[&]{
        for(int i=0;i<tree->topLevelItemCount();++i){
            auto *item=tree->topLevelItem(i);
            item->setHidden((type->currentIndex() && item->text(0)!=type->currentText()) ||
                !(item->text(1)+item->text(2)+item->text(3)).contains(search->text(),Qt::CaseInsensitive));
        }
    };
    QObject::connect(type,&QComboBox::currentIndexChanged,&dialog,filter);
    QObject::connect(search,&QLineEdit::textChanged,&dialog,filter);
    QObject::connect(tree,&QTreeWidget::itemDoubleClicked,&dialog,[&](QTreeWidgetItem *item){
        auto s=item->text(3);
        if(titles.contains(s)){
            auto id=item->data(0,Qt::UserRole).toString();
            if(!QStringList{"STEP_LINKS","PROCESS_LINKS","RESOURCES","PROCESSES","PATH_SEGMENTS","ROUTES","MATERIALS"}.contains(s))id.clear();
            manage(&dialog,doc,s,id);
            dialog.accept();
        }else if(s=="PROJECT" || s=="CALENDAR"){projectSettings(&dialog,doc);dialog.accept();}
        else if(s=="CALENDAR_EXCEPTIONS"){calendarEditor(&dialog,doc);dialog.accept();}
    });
    dialog.resize(1130,620);
    dialog.exec();
}

void forms::sequenceDialog(QWidget *parent,ProjectDocument &doc){
    auto input=doc.snapshot();
    if(!input || !input->model.availableResources)return;
    auto rev=doc.revision();
    QMap<int,QString> faces;
    for(const auto &r:*input->model.availableResources)if(r.enabled && r.servesAsWorkface())
        faces[r.id]=resourceId(r)+" "+r.name;
    QMap<int,QVector<Activity>> groups;
    QSet<int> parents;
    for(const auto &a:input->model.tasks)if(a.parentId)parents.insert(*a.parentId);
    for(const auto &a:input->model.tasks)if(a.parentId && !parents.contains(a.id))
        for(auto q:a.requirements)if(faces.contains(q.resourceId)){
            groups[*a.parentId].append(a);
            break;
        }
    Form f(parent,"同一工序按作业面串联");
    auto *summary=new QComboBox;
    summary->setObjectName("workfaceSequenceSummary");
    for(const auto &a:input->model.tasks)if(groups.value(a.id).size()>=2)
        summary->addItem(activityId(a)+" "+a.name,a.id);
    if(!summary->count()){
        QMessageBox::information(parent,"作业面串联","请先拆分至少两个作业面。");
        return;
    }
    f.row("工序",summary);
    auto *list=new QListWidget;
    list->setObjectName("workfaceSequenceOrder");
    list->setDragDropMode(QAbstractItemView::InternalMove);
    list->setMinimumHeight(275);
    f.row("拖动排列顺序",list);
    auto refresh=[&]{
        list->clear();
        auto tasks=groups.value(summary->currentData().toInt());
        std::sort(tasks.begin(),tasks.end(),[](const auto &a,const auto &b){
            return std::tie(a.sortOrder,a.id)<std::tie(b.sortOrder,b.id);
        });
        for(const auto &a:tasks)for(auto q:a.requirements)if(faces.contains(q.resourceId)){
            auto *row=new QListWidgetItem(faces[q.resourceId]+" · "+activityId(a)+" "+a.name,list);
            row->setData(Qt::UserRole,a.id);
            row->setCheckState(Qt::Checked);
            break;
        }
    };
    QObject::connect(summary,&QComboBox::currentIndexChanged,&f,refresh);
    refresh();
    auto *lag=new QSpinBox;
    lag->setRange(0,3650000);
    f.row("间隔天数",lag);
    auto *days=new QComboBox;
    days->addItems({"自然日","工作日"});
    f.row("日历",days);
    while(f.submit()){
        QVector<int> ordered;
        for(int i=0;i<list->count();++i)if(list->item(i)->checkState()==Qt::Checked)
            ordered<<list->item(i)->data(Qt::UserRole).toInt();
        auto errors=doc.sequenceFaces(rev,summary->currentData().toInt(),ordered,lag->value(),
            days->currentIndex()?LagCalendar::Workday:LagCalendar::CalendarDay);
        if(checked(parent,errors) || rev!=doc.revision())return;
    }
}
void splitFaces(QWidget *parent,text::ProjectDocument &doc,int id){
    auto input=doc.snapshot();
    if(!input || !input->model.availableResources)return;
    auto rev=doc.revision();
    Form form(parent,"按作业面拆分");
    QSet<int> existing;
    for(const auto &a:input->model.tasks)if(a.parentId==id)
        for(auto q:a.requirements)existing.insert(q.resourceId);
    auto *table=new QTableWidget(0,2);
    table->setHorizontalHeaderLabels({"作业面","每面分钟（0 跳过）"});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->setMinimumHeight(300);
    QMap<int,QSpinBox *> durations;
    QMap<int,QString> faceNames;
    for(const auto &r:*input->model.availableResources)if(r.enabled && r.servesAsWorkface()){
        int i=table->rowCount();
        table->insertRow(i);
        auto *item=new QTableWidgetItem(text::resourceId(r)+" "+r.name);
        faceNames[r.id]=text::resourceId(r)+" "+r.name;
        item->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable);
        table->setItem(i,0,item);
        auto *spin=new QSpinBox;
        spin->setRange(0,INT_MAX);
        if(existing.contains(r.id)){
            spin->setSpecialValueText("已有子任务");
            spin->setEnabled(false);
        }
        table->setCellWidget(i,1,spin);
        durations[r.id]=spin;
    }
    form.row("",table);
    if(existing.isEmpty())form.row("",new QLabel("拆分后原任务每条入边传播到所有作业面子任务，每条出边从所有子任务连接到原后继；不会自动串联各作业面。"));
    auto *all=new QSpinBox;
    all->setRange(0,INT_MAX);
    form.row("统一分钟",all);
    QObject::connect(all,&QSpinBox::valueChanged,&form,[&](int minutes){
        for(auto *spin:durations)if(spin->isEnabled())spin->setValue(minutes);
    });
    QComboBox *policyBox=nullptr;
    if(!existing.isEmpty()){
        policyBox=new QComboBox;
        policyBox->setObjectName("splitInheritance");
        policyBox->addItem("有外部关系时请明确选择",int(ProjectDocument::SplitPolicy::Whole));
        policyBox->addItem("复制所有已有子任务的共同外部关系",int(ProjectDocument::SplitPolicy::CopyCommon));
        policyBox->addItem("仅新增作业面，不继承外部约束",int(ProjectDocument::SplitPolicy::AddOnly));
        form.row("补建作业面继承",policyBox);
        form.row("",new QLabel("共同关系可能包含手工边，尤其是仅有一个子任务时。请核对预览。"));
    }
    if(!form.submit() || rev!=doc.revision())return;
    QMap<int,int> minutes;
    for(auto [face,spin]:durations.asKeyValueRange())if(spin->value())minutes[face]=spin->value();
    if(minutes.isEmpty())return;
    auto policy=policyBox?ProjectDocument::SplitPolicy(policyBox->currentData().toInt())
                        :ProjectDocument::SplitPolicy::Whole;
    ProjectDocument draft=doc;
    const auto errors=draft.split(id,minutes,policy);
    if(!errors.isEmpty()){
        QMessageBox::warning(parent,"无法拆分",errors.first().message);
        return;
    }
    if(draft.revision()==doc.revision())return;
    const auto after=draft.snapshot();
    if(!after)return;
    QMap<int,QString> oldNames,newNames;
    for(const auto &a:input->model.tasks)oldNames[a.id]=text::activityId(a)+" "+a.name;
    for(const auto &a:after->model.tasks)newNames[a.id]=text::activityId(a)+" "+a.name;
    QSet<int> oldIds;
    for(const auto &a:input->model.tasks)oldIds.insert(a.id);
    QStringList newTasks;
    for(const auto &a:after->model.tasks)if(!oldIds.contains(a.id)){
        QStringList facesForTask;
        for(const auto &q:a.requirements)if(faceNames.contains(q.resourceId))facesForTask<<faceNames.value(q.resourceId);
        newTasks<<QString("%1  %2  作业面=%3  工期=%4 分钟").arg(text::activityId(a),a.name,
            facesForTask.join(QStringLiteral("、")),QString::number(a.durationMinutes));
    }
    auto describe=[&](const Dependency &d,const QMap<int,QString> &names){
        return QString("%1 → %2  间隔=%3 %4  类别=%5  来源=%6")
            .arg(names.value(d.predecessor,QString::number(d.predecessor)),
                 names.value(d.successor,QString::number(d.successor)),
                 QString::number(d.lagDays,'g',17),
                 d.calendar==LagCalendar::Workday?QStringLiteral("工作日"):QStringLiteral("自然日"),
                 d.category,d.sourceType);
    };
    auto dependencyMap=[&](const Input &in){
        QMap<QString,Dependency> map;
        for(const auto &d:in.model.dependencies)map[QString("%1>%2").arg(d.predecessor).arg(d.successor)]=d;
        return map;
    };
    auto sameDependency=[](const Dependency &a,const Dependency &b){
        return a.lagDays==b.lagDays && a.calendar==b.calendar && a.category==b.category;
    };
    const auto oldDeps=dependencyMap(*input),newDeps=dependencyMap(*after);
    QStringList addedEdges,removedEdges;
    for(auto it=oldDeps.cbegin();it!=oldDeps.cend();++it){
        auto found=newDeps.constFind(it.key());
        if(found==newDeps.cend() || !sameDependency(it.value(),found.value()))
            removedEdges<<describe(it.value(),oldNames);
    }
    for(auto it=newDeps.cbegin();it!=newDeps.cend();++it){
        auto found=oldDeps.constFind(it.key());
        if(found==oldDeps.cend() || !sameDependency(it.value(),found.value()))
            addedEdges<<describe(it.value(),newNames);
    }
    QStringList details;
    details<<"受影响的汇总任务：";
    details<<newNames.value(id,QString("T%1").arg(id));
    details<<"新增作业面子任务：";
    details<<(newTasks.isEmpty()?QStringList{"（无）"}:newTasks);
    details<<"将新增的关系：";
    details<<(addedEdges.isEmpty()?QStringList{"（无）"}:addedEdges);
    details<<"将移除或替换的原关系：";
    details<<(removedEdges.isEmpty()?QStringList{"（无）"}:removedEdges);
    const QString strategy=!policyBox?"初次拆分，整体继承":
        policy==ProjectDocument::SplitPolicy::Whole?"无可继承的外部关系":policyBox->currentText();
    details<<"继承策略："<<strategy;
    QMessageBox confirm(QMessageBox::Question,"拆分预览",
        QString("将新增 %1 个子任务、新增 %2 条关系，并移除或替换 %3 条原关系。\n确认应用本次拆分？")
            .arg(newTasks.size()).arg(addedEdges.size()).arg(removedEdges.size()),
        QMessageBox::Ok|QMessageBox::Cancel,parent);
    if(policyBox)confirm.setInformativeText(strategy+"。请展开详细信息核对关系。");
    confirm.setDefaultButton(QMessageBox::Cancel);
    previewDiff(confirm,doc.bytes(),draft.bytes(),details);
    if(confirm.exec()==QMessageBox::Ok)acceptPreview(parent,doc,std::move(draft));
}
void flowFaces(QWidget *parent,text::ProjectDocument &doc,int id){
    auto input=doc.snapshot();
    if(!input || !input->model.availableResources)return;
    auto rev=doc.revision();
    QMap<int,QString> names;
    for(const auto &r:*input->model.availableResources)if(r.enabled && r.servesAsWorkface())
        names[r.id]=text::resourceId(r)+" "+r.name;
    QMap<int,QMap<int,int>> byParent;
    for(const auto &a:input->model.tasks)if(a.parentId)
        for(auto q:a.requirements)if(names.contains(q.resourceId))byParent[*a.parentId][q.resourceId]=a.id;
    Form form(parent,"作业面流水");
    auto *target=new QComboBox;
    target->setEditable(true);
    target->setInsertPolicy(QComboBox::NoInsert);
    for(const auto &a:input->model.tasks)if(a.id!=id && byParent.contains(a.id))
        target->addItem(text::activityId(a)+" "+a.name,a.id);
    form.row("后继汇总",target);
    auto *lag=new QSpinBox;
    lag->setMaximum(3650000);
    form.row("间隔自然日",lag);
    auto *preview=new QListWidget;
    form.row("共同作业面",preview);
    auto show=[&]{
        preview->clear();
        auto right=byParent.value(target->currentData().toInt());
        for(auto [face,left]:byParent[id].asKeyValueRange())if(right.contains(face))
            preview->addItem(names[face]+QString("   T%1 → T%2").arg(left).arg(right[face]));
    };
    QObject::connect(target,&QComboBox::currentIndexChanged,&form,show);
    show();
    if(form.submit() && rev==doc.revision() && target->currentText()==target->itemText(target->currentIndex()))
        checked(parent,doc.flow(id,target->currentData().toInt(),lag->value()));
}
}
