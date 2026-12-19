#include "pfl_form_p.h"
#include <QSplitter>
#include <QTabWidget>
#include <QStandardPaths>
#include <QDir>
#include <QCoreApplication>
#include <QGraphicsView>
#include <QGraphicsItem>
#include <cmath>
#include <QTimer>

namespace pf::ui {
using namespace forms;
static QString resourceLinks(const ProjectDocument &doc,const QString &resource){
    const auto input=doc.snapshot();
    if(!input)return "项目尚未通过解析和校验，无法查询关联任务。";
    QMap<QString,QStringList> links;
    auto add=[&](const QString &id,const QString &kind){
        if(!links[id].contains(kind))links[id]<<kind;
    };
    for(const auto &r:doc.records()){
        const auto id=value(r,"@id");
        if(r.at.section=="ACTUALS" && value(r,"crew")==resource)add(id,"实际班组");
        if(value(r,"@resource")!=resource)continue;
        if(r.at.section=="REQUIREMENTS")add(id,"资源需求");
        else if(r.at.section=="ACTUAL_OCCUPANCY")add(id,"实际占用");
        else if(r.at.section=="SPACE_CONDITIONS")add(id,"空间前提");
        else if(r.at.section=="SPACE_EFFECTS")add(id,"完成效果");
    }
    QStringList rows;
    for(const auto &task:input->model.tasks){
        const auto id=text::activityId(task);
        for(const auto &binding:task.resources)
            if(text::resourceId(binding)==resource)add(id,"直接绑定");
        if(links.contains(id))rows<<id+"  "+task.name+"  ·  "+links.value(id).join("、");
    }
    return rows.isEmpty()?QString("没有关联任务或事件"):rows.join("\n");
}
static void transfer(QWidget *parent,ProjectDocument &doc,const ProjectDocument &source){
    auto rev=doc.revision();
    QDialog dialog(parent);
    dialog.setWindowTitle("选择工序 · "+QFileInfo(source.filePath()).fileName());
    auto *layout=new QVBoxLayout(&dialog);
    auto *filter=new QLineEdit;
    filter->setPlaceholderText("搜索名称、编号、工种");
    auto *list=new QListWidget;
    layout->addWidget(filter);
    layout->addWidget(list);
    QMap<int,QString> names;
    QMultiMap<int,int> edges;
    for(const auto &r:source.records()){
        if(r.at.section=="PROCESSES"){
            auto title=r.at.entity+"  "+value(r,"name")+"  "+value(r,"trade");
            names[r.at.entity.toInt()]=title;
            auto *row=new QListWidgetItem(title,list);
            row->setData(Qt::UserRole,r.at.entity);
            row->setCheckState(Qt::Unchecked);
        }else if(r.at.section=="PROCESS_LINKS"){
            int a=value(r,"from").toInt(),b=value(r,"to").toInt();
            edges.insert(a,b);edges.insert(b,a);
        }
    }
    list->setObjectName("processChoices");
    auto *closure=new QCheckBox("同时复制关联工序（取消勾选将跳过跨范围衔接）");
    closure->setChecked(true);
    layout->addWidget(closure);
    auto *preview=new QListWidget;
    layout->addWidget(new QLabel("将创建独立副本，同名工种保留目标颜色。以下为额外关联工序"));
    layout->addWidget(preview);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("复制");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    layout->addWidget(buttons);
    QSet<int> selected,all;
    auto update=[&]{
        selected.clear();preview->clear();
        for(int i=0;i<list->count();++i)if(list->item(i)->checkState()==Qt::Checked)
            selected.insert(list->item(i)->data(Qt::UserRole).toInt());
        all=selected;
        auto queue=selected.values();
        while(!queue.empty()){
            int id=queue.takeFirst();
            for(int other:edges.values(id))if(!all.contains(other)){
                all.insert(other);queue<<other;preview->addItem(names.value(other));
            }
        }
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!selected.empty());
    };
    QObject::connect(list,&QListWidget::itemChanged,&dialog,update);
    QObject::connect(filter,&QLineEdit::textChanged,&dialog,[&]{
        for(int i=0;i<list->count();++i)list->item(i)->setHidden(!list->item(i)->text().contains(filter->text(),Qt::CaseInsensitive));
    });
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    update();
    dialog.resize(540,480);
    if(dialog.exec()!=QDialog::Accepted || selected.empty())return;
    auto changes=doc.copyProcesses(source,closure->isChecked()?all:selected);
    if(!changes.empty())checked(parent,doc.applyChanges(rev,changes));
}

void libraryDialog(QWidget *parent,ProjectDocument &project,bool create){
    auto base=QCoreApplication::instance()->property("portableData").toString();
    if(base.isEmpty())base=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    base+="/libraries";
    QDir().mkpath(base);
    auto file=create?QFileDialog::getSaveFileName(parent,"新建公共库",base+"/公共库.pfl","PFL (*.pfl)"):
        QFileDialog::getOpenFileName(parent,"打开公共库",base,"PFL (*.pfl)");
    if(file.isEmpty())return;
    if(create && !file.endsWith(".pfl",Qt::CaseInsensitive))file+=".pfl";
    if((create && QFileInfo::exists(file)) || QFileInfo(file)==QFileInfo(project.filePath())){
        QMessageBox::warning(parent,"公共库","请选择独立库文件，新建库不可覆盖已有文件。");return;
    }
    ProjectDocument library;
    if(!checked(parent,create?library.create(file):library.open(file)))return;
    QDialog dialog(parent);
    auto *layout=new QVBoxLayout(&dialog);
    auto action=[&](QString title,auto fn){
        auto *b=new QPushButton(title);
        layout->addWidget(b);
        QObject::connect(b,&QPushButton::clicked,&dialog,fn);
    };
    auto *path=new QLabel(file);
    path->setTextFormat(Qt::PlainText);
    layout->addWidget(path);
    dialog.setWindowTitle("公共工序库");
    action("浏览与编辑工序",[&]{catalogWorkspace(&dialog,library,false,{});});
    action("工种管理",[&]{manage(&dialog,library,"TRADES");});
    action("选择库工序复制到当前工程",[&]{transfer(&dialog,project,library);});
    action("选择工程工序复制到库",[&]{transfer(&dialog,library,project);});
    action("保存公共库",[&]{checked(&dialog,library.save());});
    action("另存副本",[&]{
        auto dest=QFileDialog::getSaveFileName(&dialog,"另存副本",file,"PFL (*.pfl)");
        if(dest.isEmpty())return;
        if(!dest.endsWith(".pfl",Qt::CaseInsensitive))dest+=".pfl";
        if(QFileInfo::exists(dest)){QMessageBox::warning(&dialog,"另存副本","目标已存在");return;}
        auto copy=library;
        checked(&dialog,copy.saveAs(dest));
    });
    action("关闭",[&]{dialog.accept();});
    do{
        dialog.exec();
        if(!library.dirty())break;
        auto choice=QMessageBox::question(parent,"公共库","保存公共库修改？",QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel);
        if(choice==QMessageBox::Discard || (choice==QMessageBox::Save && checked(parent,library.save())))break;
    }while(true);
}

static void routeDraft(QWidget *parent,ProjectDocument &doc,QString owner,Document original){
    QDialog dialog(parent);
    dialog.setWindowTitle("路线草稿 · 调整后统一验证");
    auto rev=doc.revision();
    auto *layout=new QVBoxLayout(&dialog);
    auto *list=new QListWidget;
    list->setDragDropMode(QAbstractItemView::InternalMove);
    layout->addWidget(new QLabel("拖动排序，双击切换方向。提交前将检查连通性和单向限制。"));
    layout->addWidget(list);
    QMap<QString,Record> records,segments;
    auto *available=new QComboBox;
    for(auto r:doc.records())if(r.at.section=="PATH_SEGMENTS"){
        segments[r.at.entity]=r;
        available->addItem(r.at.entity+" "+value(r,"name"),r.at.entity);
    }
    auto render=[&](QListWidgetItem *item){
        auto r=records.value(item->data(Qt::UserRole).toString());
        auto segment=segments.value(value(r,"segment"));
        auto a=value(segment,"from"),b=value(segment,"to");
        if(value(r,"reverse")=="true")std::swap(a,b);
        item->setText(a+" → "+b+"   "+value(segment,"name")+"   "+value(r,"duration_minutes")+" 分钟");
    };
    auto append=[&](Record r){
        records[r.at.entity]=r;
        auto *item=new QListWidgetItem(list);
        item->setData(Qt::UserRole,r.at.entity);
        render(item);
    };
    for(auto r:original)append(r);
    QObject::connect(list,&QListWidget::itemDoubleClicked,&dialog,[&](QListWidgetItem *item){
        auto &r=records[item->data(Qt::UserRole).toString()];
        put(r,"reverse",value(r,"reverse")=="true"?"false":"true");render(item);
    });
    layout->addWidget(available);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    auto *add=buttons->addButton("追加路段",QDialogButtonBox::ActionRole);
    auto *remove=buttons->addButton("移除",QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    auto next=doc.nextId("ROUTE_STEPS");
    QSet<int> occupied;
    for(auto r:doc.records())if(r.at.section=="ROUTE_STEPS")occupied.insert(r.at.entity.toInt());
    QObject::connect(add,&QPushButton::clicked,&dialog,[&]{
        if(available->currentIndex()<0)return;
        Record r;
        r.at.section="ROUTE_STEPS";
        while(occupied.contains(next))++next;
        r.at.entity=QString::number(next++);
        put(r,"@id",r.at.entity);put(r,"route",owner);
        auto segment=available->currentData().toString();
        put(r,"segment",segment);
        put(r,"duration_minutes",QString::number(doc.snapshot()->catalog.segments.value(segment.toInt()).travelMinutes));
        append(r);
    });
    QObject::connect(remove,&QPushButton::clicked,&dialog,[&]{delete list->takeItem(list->currentRow());});
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    auto *diagnostic=new QLabel;
    diagnostic->setWordWrap(true);
    layout->insertWidget(3,diagnostic);
    auto changesForDraft=[&]{
        QMap<QString,Record> old;
        for(auto r:original)old[r.at.entity]=r;
        QVector<Change> changes;
        for(int i=0;i<list->count();++i){
            auto r=records.value(list->item(i)->data(Qt::UserRole).toString());
            put(r,"sort_order",QString::number(i+1));
            Change c;
            if(old.contains(r.at.entity))c.before=old.take(r.at.entity);
            c.after=r;changes<<c;
        }
        for(auto r:old)changes.append(Change{r,{}});
        return changes;
    };
    auto validate=[&]{
        auto draft=doc;
        auto errors=draft.applyChanges(rev,changesForDraft());
        diagnostic->setText(errors.empty()?QString("可提交，共 %1 个路段").arg(list->count()):errors.first().message);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(errors.isEmpty());
    };
    QObject::connect(list->model(),&QAbstractItemModel::rowsMoved,&dialog,validate);
    QObject::connect(list->model(),&QAbstractItemModel::rowsRemoved,&dialog,validate);
    QObject::connect(list,&QListWidget::itemDoubleClicked,&dialog,validate);
    QObject::connect(add,&QPushButton::clicked,&dialog,validate);
    validate();
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        if(checked(&dialog,doc.applyChanges(rev,changesForDraft())))dialog.accept();
    });
    dialog.resize(530,420);dialog.exec();
}

QString catalogWorkspace(QWidget *parent,ProjectDocument &doc,bool site,std::function<void(int,bool)> instantiate,std::function<void(text::Record)> locate,QString focus,const BusinessContext &context){
    QDialog dialog(parent);
    dialog.setWindowTitle(site?"现场空间":"工序库");
    auto *root=new QVBoxLayout(&dialog);
    auto *pages=new QTabWidget;
    root->addWidget(pages);
    auto *split=new QSplitter;
    auto button=[&](QBoxLayout *bar,QString title,auto action){
        auto *b=new QPushButton(title);
        b->setAutoDefault(false);
        bar->addWidget(b);
        QObject::connect(b,&QPushButton::clicked,&dialog,action);
        return b;
    };
    QString section=site?"ROUTES":"PROCESSES",steps=site?"ROUTE_STEPS":"WORK_STEPS";
    QString owner=site?"route":"process",target;
    auto *left=new QWidget;
    auto *side=new QVBoxLayout(left);
    auto *search=new QLineEdit;
    search->setPlaceholderText("搜索编号、名称或工种");
    side->addWidget(search);
    auto *list=new QListWidget;
    list->setObjectName("catalogList");
    side->addWidget(list);
    auto *master=new QHBoxLayout;
    side->addLayout(master);
    split->addWidget(left);
    auto *right=new QWidget;
    auto *body=new QVBoxLayout(right);
    auto *summary=new QLabel;
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    body->addWidget(summary);
    auto *tabs=new QTabBar;
    tabs->setObjectName("detailTabs");
    tabs->addTab(site?"路线步骤":"作业步骤");
    if(!site){tabs->addTab("步骤关系");tabs->addTab("工序衔接");}
    tabs->addTab("现场实例");
    body->addWidget(tabs);
    auto *tree=new QTreeWidget;
    tree->setObjectName("catalogDetails");
    tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree->setRootIsDecorated(false);
    tree->setAlternatingRowColors(true);
    body->addWidget(tree);
    auto *map=new QGraphicsView;
    map->setScene(new QGraphicsScene(map));
    map->setRenderHint(QPainter::Antialiasing);
    map->setMinimumHeight(155);
    body->addWidget(map);
    map->setVisible(site);
    auto *tools=new QHBoxLayout;
    body->addLayout(tools);
    split->addWidget(right);
    split->setStretchFactor(1,1);
    pages->addTab(split,site?"运输路线":"当前工程");
    std::function<void()> refresh;
    QVector<std::function<void()>> refreshPages;
    if(site)for(auto key:QStringList{"RESOURCES","PATH_NODES","PATH_SEGMENTS","SPACE_STATE","SPACE_CONDITIONS","SPACE_EFFECTS"}){
        auto *page=new QWidget;
        pages->addTab(page,key=="RESOURCES"?"空间与作业面":titles.value(key));
        auto *layout=new QVBoxLayout(page);
        auto *table=new QTreeWidget;
        table->setObjectName("catalogPage_"+key);
        table->setRootIsDecorated(false);
        if(key=="SPACE_STATE")table->setHeaderLabels({"空间","状态属性","状态值","确认时刻"});
        else if(key.startsWith("SPACE_"))table->setHeaderLabels({"关联任务","空间","前提/效果","状态","备注"});
        else table->setHeaderLabels({"编号","名称","类别 / 方向","起点","终点","通道 / 容量","备注"});
        layout->addWidget(table);
        auto *actions=new QHBoxLayout;
        layout->addLayout(actions);
        auto reload=[&,table,key]{
            auto selected=table->currentItem()?table->currentItem()->data(0,Qt::UserRole).toInt():0;
            table->clear();
            auto input=doc.snapshot();
            QSet<QString> spatialIds;
            if(key=="RESOURCES"){
                if(input && input->model.availableResources){
                    for(const auto &r:*input->model.availableResources)
                        if(r.servesAsWorkface() || r.type==ResourceType::Access)spatialIds.insert(text::resourceId(r));
                }else if(input){
                    for(const auto &a:input->model.tasks)for(const auto &r:a.resources)
                        if(r.servesAsWorkface() || r.type==ResourceType::Access)spatialIds.insert(text::resourceId(r));
                }
            }
            for(auto r:doc.records())if(r.at.section==key){
                if(key=="RESOURCES"){
                    // Spatial lists use the same RESOURCES records and editor; filter by real
                    // resource type/servesAsWorkface semantics so crews and non-spatial
                    // equipment never leak into workface/path views.
                    const auto type=value(r,"type").isEmpty()?QStringLiteral("resource"):value(r,"type");
                    const bool spatialRecord=type=="workface" || type=="access" ||
                        (value(r,"is_workface")=="true" && (type.isEmpty() || type=="resource"));
                    const bool spatialModel=spatialIds.contains(r.at.entity);
                    if(!spatialRecord && !spatialModel)continue;
                }
                QStringList cells;
                if(key=="SPACE_STATE"){
                    cells=QStringList{r.at.entity}+spatialCells(r)+QStringList{value(r,"at")};
                }else if(key.startsWith("SPACE_")){
                    cells=QStringList{value(r,"@id"),value(r,"@resource")}+spatialCells(r)+QStringList{value(r,"notes")};
                }else{
                    cells={r.at.entity,value(r,"name"),displayValue(value(r,key=="PATH_SEGMENTS"?"direction":"type")),
                        value(r,"from"),value(r,"to"),value(r,key=="RESOURCES"?"capacity":"resource"),value(r,"notes")};
                }
                auto *row=new QTreeWidgetItem(table,cells);
                row->setData(0,Qt::UserRole,r.at.line);
                if(selected==r.at.line)table->setCurrentItem(row);
            }
            table->resizeColumnToContents(1);
        };
        refreshPages<<reload;
        button(actions,"新增",[&,key]{manage(&dialog,doc,key,"+",0,{}, {},context);refresh();});
        auto *open=button(actions,"编辑",[&,key,table]{if(auto *item=table->currentItem()){
            const auto line=item->data(0,Qt::UserRole).toInt();
            for(const auto &r:doc.records())if(r.at.section==key && r.at.line==line){
                editBusiness(&dialog,doc,key,r,nullptr,{},false,false,false,context);
                break;
            }
            refresh();
        }});
        QObject::connect(table,&QTreeWidget::itemDoubleClicked,open,&QPushButton::click);
        button(actions,"管理与删除",[&,key]{manage(&dialog,doc,key,{},0,{}, {},context);refresh();});
        if(key=="RESOURCES"){
            button(actions,"资源日历",[&,table]{if(auto *item=table->currentItem()){calendarEditor(&dialog,doc,item->text(0));refresh();}});
            button(actions,"空间状态",[&,table]{
                if(auto *item=table->currentItem())manage(&dialog,doc,"SPACE_STATE",{},0,{},item->text(0),context);
                refresh();
            });
            button(actions,"关联任务",[&,table]{
                if(!table->currentItem())return;
                auto resource=table->currentItem()->text(0);
                QMessageBox::information(&dialog,resource+" · 关联任务",resourceLinks(doc,resource));
            });
        }
        actions->addStretch();
    }
    auto *footer=new QHBoxLayout;
    root->addLayout(footer);
    auto id=[&]{return list->currentItem()?list->currentItem()->data(Qt::UserRole).toString():QString();};
    auto kind=[&]()->QString{
        int i=tabs->currentIndex();
        if(i==tabs->count()-1)return "TASKS";
        return i==0?steps:i==1?"STEP_LINKS":"PROCESS_LINKS";
    };
    Document details;
    Record current;
    auto change=[&](bool edit){
        if(id().isEmpty())return;
        if(edit)editBusiness(&dialog,doc,section,current,nullptr,{},false,false,false,context);
        else removeTemplate(dialog,doc,current);
        refresh();
    };
    button(master,"新增",[&]{auto n=doc.nextId(section);auto rev=doc.revision();
        editBusiness(&dialog,doc,section,{},nullptr,{},false,false,false,context);
        if(rev!=doc.revision()){search->clear();refresh();
            for(int i=0;i<list->count();++i)if(list->item(i)->data(Qt::UserRole).toInt()==n)list->setCurrentRow(i);}
    });
    auto *modify=button(master,"属性",[&]{change(true);});
    auto *remove=button(master,"删除",[&]{change(false);});
    auto *add=button(tools,"新增",[&]{editBusiness(&dialog,doc,kind(),{},nullptr,id(),false,false,false,context);refresh();});
    auto *edit=button(tools,"编辑",[&]{
        int i=tree->indexOfTopLevelItem(tree->currentItem());
        if(i<0)return;
        if(kind()=="TASKS"){target=details[i].at.entity;dialog.accept();return;}
        editBusiness(&dialog,doc,kind(),details[i],nullptr,id(),false,false,false,context);refresh();
    });
    QObject::connect(tree,&QTreeWidget::itemDoubleClicked,edit,&QPushButton::click);
    auto *del=button(tools,"删除所选",[&]{
        QVector<Change> changes;
        QStringList lines;
        for(auto *item:tree->selectedItems()){
            auto r=details[tree->indexOfTopLevelItem(item)];
            lines<<r.at.entity+" "+item->text(1)+" "+item->text(2);
            changes.append(Change{r,{}});
        }
        if(!changes.empty() && QMessageBox::question(&dialog,"删除所选记录",lines.join("\n"),QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Yes){
            checked(&dialog,doc.applyChanges(doc.revision(),changes));refresh();
        }
    });
    auto move=[&](int delta){
        int i=tree->indexOfTopLevelItem(tree->currentItem());
        if(i<0 || i+delta<0 || i+delta>=details.size())return;
        auto ordered=details;
        ordered.move(i,i+delta);
        QVector<Change> changes;
        QStringList lines;
        int order=0;
        for(auto r:ordered){
            auto before=r;
            put(r,"sort_order",QString::number(++order));
            changes.append(Change{before,r});
            lines<<QString::number(order)+" · "+r.at.entity+" "+value(r,site?"segment":"name");
        }
        if(QMessageBox::question(&dialog,"确认新顺序",lines.join("\n"))==QMessageBox::Yes &&
           checked(&dialog,doc.applyChanges(doc.revision(),changes))){
            refresh();tree->setCurrentItem(tree->topLevelItem(i+delta));
        }
    };
    auto *up=button(tools,"上移",[&]{move(-1);});
    auto *down=button(tools,"下移",[&]{move(1);});
    tools->addStretch();
    if(locate)button(tools,"定位 PFL 源码",[&]{
        for(const auto &r:doc.records())if(r.at.section==section && r.at.entity==id()){
            locate(r);dialog.accept();break;
        }
    });
    auto *apply=button(tools,site?"生成物流":"创建实例",[&]{if(instantiate)instantiate(id().toInt(),site);refresh();});
    auto *draft=button(tools,"路线草稿",[&]{routeDraft(&dialog,doc,id(),details);refresh();});
    auto update=[&]{
        auto key=id(),type=kind();
        auto selected=tree->currentItem()?tree->currentItem()->text(0):QString();
        tree->clear();details.clear();summary->clear();
        bool tasks=type=="TASKS";
        draft->setVisible(site && !tasks && !key.isEmpty());
        apply->setVisible(bool(instantiate));
        {QSignalBlocker block(map->scene());map->scene()->clear();}
        map->setVisible(site && !tasks);
        for(auto *b:{modify,remove,add,edit,del,apply})b->setEnabled(!key.isEmpty());
        add->setVisible(!tasks);del->setVisible(!tasks);
        edit->setText(tasks?"定位任务":"编辑");
        up->setVisible(type==steps);down->setVisible(type==steps);
        QStringList headers;
        if(tasks)headers={"编号","任务","父级","实例","步骤"};
        else if(type!=steps)headers={"编号","前置","后继","间隔天","日历","类别"};
        else if(site)headers={"编号","路段","方向","分钟","需求","通道","容量","有效期","启停事件"};
        else headers={"编号","步骤","工种","角色","类型","分钟","顺序"};
        tree->setColumnCount(headers.size());tree->setHeaderLabels(headers);
        if(key.isEmpty()){summary->setText("请选择或新增"+titles.value(section));return;}
        QMap<QString,QMap<QString,Record>> index;
        for(const auto &r:doc.records())index[r.at.section][r.at.entity]=r;
        current=index[section][key];
        auto label=[&](QString table,QString k){return k+" "+value(index[table][k],"name");};
        auto alternate=value(current,"alternative");
        auto productivity=value(current,"productivity");
        auto standard=productivity.isEmpty()?QString("未设置生产率"):
            "生产率 "+productivity+" "+value(current,"unit")+" / 班组小时   效率 "+
            (current.fields.contains("efficiency")?value(current,"efficiency"):QString("1"));
        summary->setText(label(section,key)+"   ·   "+(current.fields.contains("trade")?value(current,"trade"):QString("杂工"))+"   "+
            (site?"备用路线 "+(alternate.isEmpty()?QString("无"):label(section,alternate)):standard)+"   "+value(current,"notes"));
        for(const auto &r:doc.records()){
            if(r.at.section!=type && !(tasks && r.at.section=="EVENTS"))continue;
            if(type=="PROCESS_LINKS"){
                if(value(r,"from")!=key && value(r,"to")!=key)continue;
            }else if(type=="STEP_LINKS"){
                if(value(index[steps][value(r,"from")],owner)!=key)continue;
            }else if(value(r,owner)!=key)continue;
            details<<r;
        }
        if(type==steps)std::sort(details.begin(),details.end(),[](const Record &a,const Record &b){
            return std::pair(value(a,"sort_order").toInt(),a.at.entity.toInt())<std::pair(value(b,"sort_order").toInt(),b.at.entity.toInt());
        });
        for(const auto &r:details){
            auto get=[&](QString k,QString fallback={}){return r.fields.contains(k)?value(r,k):fallback;};
            QStringList cells{r.at.entity};
            if(tasks)cells<<get("name")<<get("parent")<<get("instance")<<get("step");
            else if(type!=steps){
                auto table=type=="STEP_LINKS"?steps:section;
                cells<<label(table,get("from"))<<label(table,get("to"))<<get("lag_days","0")<<displayValue(get("calendar","calendar_day"))<<displayValue(get("category","process"));
            }else if(!site)cells<<get("name")<<get("trade","杂工")<<displayValue(get("role","execution"))<<displayValue(get("type","work"))<<get("duration_minutes","480")<<get("sort_order","0");
            else{
                auto seg=index["PATH_SEGMENTS"][get("segment")];
                auto a=value(seg,"from"),b=value(seg,"to"),channel=value(seg,"resource");
                if(get("reverse")=="true")std::swap(a,b);
                auto res=index["RESOURCES"][channel];
                cells<<label("PATH_SEGMENTS",get("segment"))<<(label("PATH_NODES",a)+" → "+label("PATH_NODES",b))
                    <<get("duration_minutes",value(seg,"travel_minutes"))<<get("demand","1")<<label("RESOURCES",channel)
                    <<(res.fields.contains("capacity")?value(res,"capacity"):QString("1"))
                    <<(res.fields.contains("available_from") || res.fields.contains("available_until")?
                        value(res,"available_from")+" ~ "+value(res,"available_until"):QString("不限"))
                    <<(res.fields.contains("activation") || res.fields.contains("deactivation")?
                        value(res,"activation")+" / "+value(res,"deactivation"):QString("无"));
            }
            auto *row=new QTreeWidgetItem(tree,cells);
            if(selected==r.at.entity)tree->setCurrentItem(row);
        }
        if(site && !tasks){
            auto *scene=map->scene();
            QMap<QString,QPointF> positions;
            int n=0;
            for(const auto &node:index["PATH_NODES"]){
                double angle=6.283185307*n++/index["PATH_NODES"].size();
                positions[node.at.entity]={235*std::cos(angle),75*std::sin(angle)};
            }
            auto line=[&](QString a,QString b,QColor color,int width,QString step={}){
                auto stroke=[&](QLineF segment){
                    auto *item=scene->addLine(segment,QPen(color,width));
                    if(!step.isEmpty()){
                        item->setData(0,step);
                        item->setFlag(QGraphicsItem::ItemIsSelectable);
                        item->setToolTip("路线步骤 "+step);
                        item->setZValue(1);
                    }
                };
                QLineF edge(positions[a],positions[b]);
                stroke(edge);
                for(int offset:{-28,28}){
                    QLineF arrow(edge.center(),edge.p1());
                    arrow.setLength(10);arrow.setAngle(arrow.angle()+offset);
                    stroke(arrow);
                }
            };
            for(const auto &seg:index["PATH_SEGMENTS"]){
                line(value(seg,"from"),value(seg,"to"),QColor("#a8b9cc"),1);
                if(value(seg,"direction")!="forward")line(value(seg,"to"),value(seg,"from"),QColor("#a8b9cc"),1);
            }
            for(auto r:details){
                auto seg=index["PATH_SEGMENTS"][value(r,"segment")];
                auto a=value(seg,"from"),b=value(seg,"to");
                if(value(r,"reverse")=="true")std::swap(a,b);
                line(a,b,QColor("#0875bb"),3,r.at.entity);
            }
            for(auto [nodeId,pos]:positions.asKeyValueRange()){
                scene->addEllipse(pos.x()-5,pos.y()-5,10,10,QPen(Qt::white),QBrush(QColor("#17537b")));
                scene->addSimpleText(label("PATH_NODES",nodeId))->setPos(pos+QPointF(4,-26));
            }
            scene->setSceneRect(scene->itemsBoundingRect().adjusted(-8,-8,8,8));
            map->fitInView(scene->sceneRect(),Qt::KeepAspectRatio);
        }
        for(int i=0;i<tree->columnCount();++i)tree->resizeColumnToContents(i);
    };
    QObject::connect(map->scene(),&QGraphicsScene::selectionChanged,&dialog,[tree,map]{
        auto selected=map->scene()->selectedItems();
        if(selected.empty())return;
        auto rows=tree->findItems(selected.first()->data(0).toString(),Qt::MatchExactly);
        if(!rows.empty())tree->setCurrentItem(rows.first());
    });
    QObject::connect(tree,&QTreeWidget::currentItemChanged,&dialog,[map](QTreeWidgetItem *row){
        for(auto *item:map->scene()->items())if(item->data(0).isValid()){
            bool match=row && row->text(0)==item->data(0).toString();
            static_cast<QGraphicsLineItem *>(item)->setPen(QPen(QColor(match?"#db6816":"#0875bb"),match?5:3));
            item->setZValue(match?2:1);
        }
    });
    const auto initialDepth=doc.undoDepth();
    auto *undo=button(footer,"撤销上一次操作",[&]{
        if(doc.undoDepth()>initialDepth && doc.undo())refresh();
    });
    refresh=[&]{
        undo->setEnabled(doc.undoDepth()>initialDepth);
        for(auto &reload:refreshPages)reload();
        auto previous=id();
        QSignalBlocker block(list);
        list->clear();
        for(const auto &r:doc.records())if(r.at.section==section){
            auto title=r.at.entity+"  "+value(r,"name")+"  "+value(r,"trade");
            if(!title.contains(search->text(),Qt::CaseInsensitive))continue;
            auto *item=new QListWidgetItem(title,list);
            item->setData(Qt::UserRole,r.at.entity);
            if(previous==r.at.entity)list->setCurrentItem(item);
        }
        if(!list->currentItem())list->setCurrentRow(0);
        update();
    };
    QObject::connect(search,&QLineEdit::textChanged,&dialog,refresh);
    QObject::connect(list,&QListWidget::currentRowChanged,&dialog,update);
    QObject::connect(tabs,&QTabBar::currentChanged,&dialog,update);
    if(!site)button(footer,"从 PFL 复制",[&]{
        auto file=QFileDialog::getOpenFileName(&dialog,"选择来源",{},"PFL (*.pfl)");
        ProjectDocument source;
        if(!file.isEmpty() && checked(&dialog,source.open(file)))transfer(&dialog,doc,source);
        refresh();
    });
    if(!site && instantiate){
        button(footer,"打开公共库",[&]{libraryDialog(&dialog,doc,false);refresh();});
        button(footer,"新建公共库",[&]{libraryDialog(&dialog,doc,true);refresh();});
    }
    if(!instantiate)pages->setTabText(0,"公共库 · "+QFileInfo(doc.filePath()).fileName());

    footer->addStretch();
    button(footer,"关闭",[&]{dialog.accept();});
    refresh();
    if(!focus.isEmpty()){
        if(site){
            if(focus=="RESOURCES")pages->setCurrentIndex(1);
            else if(focus=="PATH_NODES")pages->setCurrentIndex(2);
            else if(focus=="PATH_SEGMENTS")pages->setCurrentIndex(3);
            else if(focus=="SPACE_STATE")pages->setCurrentIndex(4);
            else if(focus=="SPACE_CONDITIONS")pages->setCurrentIndex(5);
            else if(focus=="SPACE_EFFECTS")pages->setCurrentIndex(6);
            else if(focus=="ROUTES" || focus=="ROUTE_STEPS")pages->setCurrentIndex(0);
        }else{
            if(focus=="STEP_LINKS")tabs->setCurrentIndex(1);
            else if(focus=="PROCESS_LINKS")tabs->setCurrentIndex(2);
            else if(focus=="TASKS")tabs->setCurrentIndex(tabs->count()-1);
            else tabs->setCurrentIndex(0);
        }
    }
    dialog.resize(1040,620);
    if(site)QTimer::singleShot(0,&dialog,update);
    dialog.exec();
    return target;
}
}
