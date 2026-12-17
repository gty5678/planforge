#include "pfl_window_p.h"
#include "task_dialog.h"
#include "pfl_tools.h"
#include <QPlainTextEdit>
#include <QComboBox>
#include <cstdio>
#include <QScopeGuard>
#include <QElapsedTimer>
#include <QCryptographicHash>
#include <QFileDialog>
#include <QScrollBar>
#include <QApplication>
#include <QInputDialog>
#include <QMessageBox>
#include <QStatusBar>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QPushButton>
#include <QRegularExpression>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QSettings>

namespace pf::ui {
QString PflWindow::preferenceKey() const {
    return "projects/"+QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(),QCryptographicHash::Sha256).toHex())+"/";
}
void PflWindow::applyDepth(){
    if(depth->value()==0)rows->expandAll();
    else if(depth->value()==1)rows->collapseAll();
    else rows->expandToDepth(depth->value()-2);
    if(!path.isEmpty())QSettings().setValue(preferenceKey()+"depth",depth->value());
}
void PflWindow::updateActions(){
    approveAction->setEnabled(current.has_value());
    saveResult->setEnabled(current.has_value());
    exportAction->setEnabled(current && qobject_cast<ChartView *>(tabs->currentWidget()));
}
bool PflWindow::ok(const QVector<text::Diagnostic> &errors){
    if(errors.isEmpty())return true;
    const auto &d=errors.first();
    QMessageBox::warning(this,"工程诊断",QString("%1 (%2,%3)\n%4").arg(d.at.file).arg(d.at.line).arg(d.at.column).arg(d.message));
    return false;
}
void PflWindow::title(){
    setWindowTitle(QFileInfo(path).fileName()+(doc.dirty()?" * 未保存":"")+
        (source->dirty()?" · 源码未应用（视图为有效版本）":"")+" — Planforge");
}
bool PflWindow::applyDraft(){
    auto rev=doc.revision();
    if(!source->apply()){
        tabs->setCurrentWidget(source);
        statusBar()->showMessage("未应用或保存。请等待校验完成，或查看源码诊断后重试。");
        return false;
    }
    if(doc.revision()!=rev)refresh();
    return true;
}
void PflWindow::bindProject(){
    source->bind(++epoch);
    watch();
    refresh();
}
void PflWindow::setPending(bool needed){
    replan.stop();
    if(pending){
        cancelAction->setEnabled(false);
        if(!needed)state->setText("待排程");
    }
    pending.reset();
    if(needed && automatic->isChecked() && !path.isEmpty()){
        pending=context();
        cancelAction->setEnabled(true);
        replan.start();
    }
}
bool PflWindow::resolveDraft(bool targeted){
    auto result=guardDraft();
    if(targeted && result==Guard::Applied){
        statusBar()->showMessage("源码已应用，原操作未执行，请重新选择目标");
        return false;
    }
    return result!=Guard::Cancel;
}
PflWindow::Guard PflWindow::guardDraft(){
    if(!source->dirty())return Guard::Continue;
    auto before=context();
    auto serial=source->editGeneration();
    QMessageBox box(QMessageBox::Question,"源码未应用","继续前如何处理源码草稿？",QMessageBox::Cancel,this);
    auto apply=box.addButton("应用并继续",QMessageBox::AcceptRole);
    apply->setEnabled(source->canApply());
    if(!source->canApply())box.setInformativeText("草稿尚未通过校验。可取消后查看诊断，校验通过后再试。");
    auto exportButton=box.addButton("导出源码草稿…",QMessageBox::ActionRole);
    auto discard=box.addButton("放弃并继续",QMessageBox::DestructiveRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if(before!=context() || serial!=source->editGeneration())return Guard::Cancel;
    if(box.clickedButton()==apply){
        if(!applyDraft())return Guard::Cancel;
        return before==context()?Guard::Continue:Guard::Applied;
    }
    if(box.clickedButton()==exportButton)source->exportDraft();
    if(box.clickedButton()!=discard)return Guard::Cancel;
    source->sync(true);
    return Guard::Continue;
}
bool PflWindow::leave(){
    if(!resolveDraft())return false;
    auto before=context();
    if(!doc.dirty())return true;
    auto choice=QMessageBox::question(this,"未保存的修改","保存当前工程？",QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel);
    if(before!=context() || source->dirty())return false;
    return choice==QMessageBox::Discard || (choice==QMessageBox::Save && ok(doc.save()));
}
void PflWindow::refresh(){
    QElapsedTimer timer;
    if(qEnvironmentVariableIsSet("PFL_MEASURE"))timer.start();
    auto timing=qScopeGuard([&]{
        if(timer.isValid())qInfo()<<"P11REFRESH"<<doc.bytes().size()<<timer.nsecsElapsed()/1000;
    });
    source->sync();
    rows->viewGeneration=++generation;
    solver.cancel(SolverProcess::State::Stale);
    setPending(false);
    cancelAction->setEnabled(false);
    auto previous=std::move(current);
    current.reset();
    chartPages.clear();
    analysis->clear();
    analysis->setColumnCount(1);
    analysis->setHeaderLabels({"未计算 · 请查看状态栏"});
    updateActions();
    bool same=displayedPath==path;
    displayedPath=path;
    if(!same){
        QSignalBlocker block(automatic);
        automatic->setChecked(QSettings().value(preferenceKey()+"autoPlan",false).toBool());
        QSignalBlocker stop(depth);
        depth->setValue(QSettings().value(preferenceKey()+"depth",0).toInt());
        gantt->setPreparedData({});
        network->setPreparedData({});
        single->setPreparedData({});
        for(const auto &restore:chartPreferences)restore(preferenceKey());
    }
    int selected=same && rows->currentItem()?rows->currentItem()->data(0,Qt::UserRole).toInt():0;
    int scroll=same?rows->verticalScrollBar()->value():0;
    QSet<int> folded;
    if(same)for(auto [id,item]:taskRows.asKeyValueRange())
        if(item->childCount() && !item->isExpanded())folded.insert(id);
    timeline->clear();
    auto selectedResource=same && resourcesView->currentItem()?resourcesView->currentItem()->text(0):QString();
    int resourceScroll=same?resourcesView->verticalScrollBar()->value():0;
    resourcesView->clear();
    crewCalendar->clear();
    records->clear();
    for(const auto &r:doc.records()){
        QStringList values;
        for(auto [key,f]:r.fields.asKeyValueRange())values<<key+"="+f.value;
        new QTreeWidgetItem(records,{r.at.section,values.join("  ")});
    }
    taskRows.clear();
    rows->clear();

    title();
    const auto input=doc.snapshot();
    if(!input)return;
    QMap<int,Resource> pool;
    if(input->model.availableResources)for(const auto &r:*input->model.availableResources)pool[r.id]=r;
    auto ordered=input->model.tasks;
    std::sort(ordered.begin(),ordered.end(),[](const Activity &a,const Activity &b){
        return std::tie(a.sortOrder,a.id)<std::tie(b.sortOrder,b.id);
    });
    for(const auto &a:ordered){
        auto *item=new TaskItem({text::activityId(a),a.name,QString::number(a.durationMinutes)});
        item->setData(0,Qt::UserRole,a.id);
        static const QMap<QString,QString> types{{"work","施工"},{"logistics","物流"},{"inspection","验收"},{"milestone","事件"},{"wait","等待"}};
        item->setText(6,types.value(token(a.type),token(a.type)));
        item->setText(7,a.trade);
        item->setText(8,a.noisy?"是":"否");
        item->setText(9,a.notes);
        if(a.processTemplateId)item->setText(11,input->catalog.processes.value(*a.processTemplateId).name);
        item->setText(12,a.type==ActivityType::Milestone?token(a.eventStatus):text::executionName(a.execution.status));
        if(input->catalog.trades.contains(a.trade))item->setForeground(7,QColor(input->catalog.trades[a.trade].color));
        item->setText(13,text::timestamp(a.earliestStart));
        QStringList spaces,other;
        for(const auto &q:a.requirements){
            auto r=pool.value(q.resourceId);
            (r.servesAsWorkface() || r.type==ResourceType::Access?spaces:other)<<r.name+" × "+QString::number(q.demand);
        }
        item->setText(14,spaces.join("、"));
        item->setText(15,other.join("、"));
        taskRows[a.id]=item;
    }
    for(const auto &a:ordered){
        if(a.parentId)taskRows[*a.parentId]->addChild(taskRows[a.id]);
        else rows->addTopLevelItem(taskRows[a.id]);
    }
    for(auto [id,item]:taskRows.asKeyValueRange()){
        if(item->childCount()){
            item->setText(6,QString("汇总（%1 项）").arg(item->childCount()));
            item->setText(2,"—");
            auto font=item->font(1);
            font.setBold(true);
            item->setFont(1,font);
        }
        item->setExpanded(!folded.contains(id));
    }
    if(!same)applyDepth();
    rows->setCurrentItem(taskRows.value(selected));
    rows->verticalScrollBar()->setValue(scroll);
    if(input->model.availableResources)for(const auto &r:*input->model.availableResources)
        (new QTreeWidgetItem(resourcesView,{text::resourceId(r),r.name,token(r.type),QString::number(r.capacity,'g',16),r.skills.join("、"),r.enabled?"是":"否",r.notes}))->setData(0,Qt::UserRole,text::resourceId(r));
    if(!selectedResource.isEmpty()){
        auto matches=resourcesView->findItems(selectedResource,Qt::MatchExactly);
        if(!matches.empty())resourcesView->setCurrentItem(matches.first());
    }
    resourcesView->verticalScrollBar()->setValue(resourceScroll);
    QStringList legend;
    for(const auto &trade:input->catalog.trades)
        legend<<"<span style='color:"+QColor(trade.color).name()+"'>■</span> "+trade.name.toHtmlEscaped();
    tradeLegend->setText(legend.join("　"));
    tradeLegend->setToolTip(legend.join("<br>"));
    if(manualSolve)return;
    if(previous && same){
        gantt->setPreparedData({});
        network->setPreparedData({});
        single->setPreparedData({});
    }
    finishCard->setText("暂无有效完工日期");
    state->setText(previous && same?"结果已过期":"未排程");
    for(auto *chart:QList<ChartView *>{gantt,network,single})chart->setEnabled(false);
    statusBar()->showMessage("双击任务或事件编辑设置。排程结果待更新");
    if(previous && same && previous->inputDigest==text::fingerprint(*input))request(previous);
    else setPending(true);
}
void PflWindow::watch(){
    if(!watcher.files().isEmpty())watcher.removePaths(watcher.files());
    if(!watcher.directories().isEmpty())watcher.removePaths(watcher.directories());
    if(QFileInfo::exists(path))watcher.addPath(path);
    watcher.addPath(QFileInfo(path).absolutePath());
    QSettings settings;
    auto recent=settings.value("recentPfl").toStringList();
    recent.removeAll(path);
    recent.prepend(path);
    settings.setValue("recentPfl",recent.mid(0,10));
}
void PflWindow::choose(bool create){
    const QString filter="PFL 工程 (*.pfl *.pf)";
    auto selected=create?QFileDialog::getSaveFileName(this,"新建工程","工程.pfl",filter):
                         QFileDialog::getOpenFileName(this,"打开工程",{},filter);
    if(create && !selected.isEmpty() && QFileInfo(selected).suffix().isEmpty())selected+=".pfl";
    if(!selected.isEmpty() && leave())load(selected,create);
}
void PflWindow::editTask(int id,std::optional<int> parentId){
    if(!resolveDraft(id!=0 || parentId.has_value()))return;
    const auto input=doc.snapshot();
    if(!input)return;
    TaskDialog::Options options;
    options.dayStart=input->model.calendar.sessions.first().first;
    options.trades=input->catalog.trades.values();
    options.processes=input->catalog.processes.values();
    QMap<int,Resource> resources;
    if(input->model.availableResources)
        for(const auto &r:*input->model.availableResources)resources[r.id]=r;
    const auto descendants=doc.taskDescendants(id);
    const QSet<int> descendantIds(descendants.begin(),descendants.end());
    QSet<int> parents;
    Activity task;
    task.parentId=parentId;
    for(const auto &a:input->model.tasks){
        if(a.id==id)task=a;
        if(a.parentId)parents.insert(*a.parentId);
        if(a.type!=ActivityType::Milestone)options.tasks.append(a);
        for(const auto &r:a.resources)resources[r.id]=r;
    }
    if(id && !task.id)return;
    options.resources=resources.values();
    options.descendants=descendants;
    if(!descendants.isEmpty()){
        qint64 total=0;
        options.splitSummary=true;
        for(const auto &a:input->model.tasks)if(descendantIds.contains(a.id)){
            options.splitSummary &= a.name==task.name;
            if(!parents.contains(a.id))total+=a.durationMinutes;
        }
        task.durationMinutes=int(std::min<qint64>(total,INT_MAX));
        if(total>INT_MAX)options.splitSummary=false;
    }
    TaskDialog dialog(options,task,this);
    const auto original=context();
    const auto revision=doc.revision();
    dialog.commit=[&]{
        if(original!=context())return false;
        auto edited=dialog.task();
        if(!id){
            edited.id=1;
            for(auto existing:input->locations.keys()){
                if(existing!=edited.id)break;
                ++edited.id;
            }
        }
        const auto errors=doc.editTask(edited,dialog.resourceIds(),dialog.applyTradeToChildren(),dialog.editsSplitTotal());
        if(errors.isEmpty())id=edited.id;
        return ok(errors);
    };
    if(dialog.exec()==QDialog::Accepted && doc.revision()!=revision){
        refresh();
        rows->setCurrentItem(taskRows.value(id));
    }
}
void PflWindow::editRecord(int index){
    if(!resolveDraft(index>=0) || path.isEmpty())return;
    auto original=context();
    auto revision=doc.revision();
    text::Record record;
    if(index>=0)record=doc.records().at(index);
    else {
        auto sections=text::sectionArguments().keys();
        sections.removeOne("FORMAT");
        record.at.section=QInputDialog::getItem(this,"新增记录","分区",sections,0,false);
        if(record.at.section.isEmpty())return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(record.at.section);
    QVBoxLayout layout(&dialog);
    QTableWidget table(0,3);
    table.setHorizontalHeaderLabels({"字段","值","字符串"});
    table.horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);
    layout.addWidget(&table);
    auto field=[&](const QString &key,const QString &value,bool quoted){
        int i=table.rowCount();
        table.insertRow(i);
        auto *label=new QTableWidgetItem(key);
        if(!key.isEmpty())label->setFlags(label->flags() & ~Qt::ItemIsEditable);
        table.setItem(i,0,label);
        auto *editor=new QTableWidgetItem(value);
        if(index>=0 && key=="@id")editor->setFlags(editor->flags() & ~Qt::ItemIsEditable);
        table.setItem(i,1,editor);
        auto *check=new QTableWidgetItem;
        check->setCheckState(quoted?Qt::Checked:Qt::Unchecked);
        table.setItem(i,2,check);
    };
    for(const auto &key:text::sectionArguments().value(record.at.section))
        field(key,key=="@arrow"?"->":record.fields.value(key).value,false);
    for(auto [key,f]:record.fields.asKeyValueRange())if(!key.startsWith('@'))field(key,f.value,f.quoted);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    auto *add=buttons.addButton("添加字段",QDialogButtonBox::ActionRole);
    connect(add,&QPushButton::clicked,&dialog,[&]{field({}, {},false);});
    auto *remove=buttons.addButton("删除字段",QDialogButtonBox::ActionRole);
    connect(remove,&QPushButton::clicked,&dialog,[&]{
        int row=table.currentRow();
        if(row>=0 && !table.item(row,0)->text().startsWith('@'))table.removeRow(row);
    });
    layout.addWidget(&buttons);
    connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(&buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        if(original!=context()){dialog.reject();return;}
        record.fields.clear();
        for(int i=0;i<table.rowCount();++i){
            auto key=table.item(i,0)->text();
            if(record.fields.contains(key) || (!key.startsWith('@') && !QRegularExpression("^[a-z][a-z_0-9]*$").match(key).hasMatch())){
                QMessageBox::warning(&dialog,"工程诊断","字段名无效或重复");
                return;
            }
            record.fields[key]={record.at,table.item(i,1)->text(),table.item(i,2)->checkState()==Qt::Checked};
        }
        if(ok(index<0?doc.insertRecord(record):doc.updateRecord(index,record)))dialog.accept();
    });
    dialog.resize(620,460);
    if(dialog.exec()==QDialog::Accepted && revision!=doc.revision())refresh();
}
void PflWindow::externalChange(){
    if(path.isEmpty())return;
    if(!watcher.files().contains(path) && QFileInfo::exists(path))watcher.addPath(path);
    if(!doc.changedOnDisk())return;
    if(QApplication::activeModalWidget()){debounce.start();return;}
    if(!doc.dirty() && !source->dirty()){
        auto errors=doc.open(path);
        if(!errors.empty()){statusBar()->showMessage("磁盘错误，保留有效版本 · "+errors.first().message);return;}
        bindProject();
        statusBar()->showMessage("已重载外部版本，工程撤销历史已重置",8000);
        return;
    }
    text::ProjectDocument external;
    const auto errors=external.open(path);
    QMessageBox prompt(QMessageBox::Warning,"磁盘文件已修改",
        errors.isEmpty()?"本地修改尚未保存。":"保留本地，无法读取外部版本 · "+errors.first().message,QMessageBox::NoButton,this);
    auto *keep=prompt.addButton("保留本地",QMessageBox::RejectRole);
    keep->setObjectName("keepLocal");
    auto *review=prompt.addButton("比较与合并…",QMessageBox::ActionRole);
    review->setEnabled(errors.isEmpty());
    auto *copy=prompt.addButton("另存副本",QMessageBox::ActionRole);
    auto exportButton=source->dirty()?prompt.addButton("导出源码草稿…",QMessageBox::ActionRole):nullptr;
    auto before=context();
    auto serial=source->editGeneration();
    prompt.setDefaultButton(keep);
    prompt.exec();
    if(before!=context() || serial!=source->editGeneration())return;
    if(exportButton && prompt.clickedButton()==exportButton)source->exportDraft();
    else if(prompt.clickedButton()==review){
        const auto local=source->localBytes();
        if(!local){QMessageBox::warning(this,"合并","无法无损读取草稿，请先导出或处理草稿");return;}
        const auto base=doc.savedBytes(),remote=external.bytes();
        auto merged=text::mergeLines(base,*local,remote);
        QDialog dialog(this);
        dialog.setWindowTitle("三方比较 · 应用后以此次外部版本为保存基线，尚不写盘");
        auto layout=new QVBoxLayout(&dialog);
        auto pages=new QTabWidget;
        layout->addWidget(pages);
        auto page=[&](QString name,QString value){
            auto view=new QPlainTextEdit(value);
            view->setReadOnly(true);
            pages->addTab(view,name);
            return view;
        };
        page("基线 → 本地",sourceDiff(base,*local));
        page("基线 → 外部",sourceDiff(base,remote));
        page("当前有效工程",QString::fromUtf8(doc.bytes()));
        page("本地全文",QString::fromUtf8(*local));
        page("外部全文",QString::fromUtf8(remote));
        auto seed=merged.value_or(*local);
        auto draft=page("合并草稿",QString::fromUtf8(seed));
        draft->setReadOnly(false);
        pages->setCurrentWidget(draft);
        auto choice=new QComboBox;
        choice->addItems({merged?"采用合并草稿（请审查）":"有冲突或无法自动合并，请手动编辑本地草稿",
                          "采用本地全文","采用外部全文（放弃本地草稿）"});
        layout->addWidget(choice);
        if(!merged){
            auto resolve=new QPushButton("逐处选择冲突版本…");
            layout->addWidget(resolve);
            connect(draft->document(),&QTextDocument::modificationChanged,resolve,&QPushButton::setDisabled);
            connect(resolve,&QPushButton::clicked,&dialog,[&,resolve]{
                bool cancelled=false;
                auto choose=[&](int line,const QByteArray &ours,const QByteArray &theirs)->std::optional<QByteArray>{
                    QMessageBox box(QMessageBox::Question,"冲突选择",QString("基线第 %1 行起，请核对两端内容").arg(line),
                                    QMessageBox::Cancel,&dialog);
                    box.setTextFormat(Qt::PlainText);
                    box.setInformativeText("本地\n"+QString::fromUtf8(ours.left(400))+"\n外部\n"+QString::fromUtf8(theirs.left(400)));
                    box.setDetailedText("本地\n"+QString::fromUtf8(ours)+"\n外部\n"+QString::fromUtf8(theirs));
                    auto a=box.addButton("本处用本地",QMessageBox::ActionRole);
                    auto b=box.addButton("本处用外部",QMessageBox::ActionRole);
                    box.setDefaultButton(QMessageBox::Cancel);
                    box.exec();
                    if(box.clickedButton()==a)return ours;
                    if(box.clickedButton()==b)return theirs;
                    cancelled=true;return {};
                };
                merged=text::mergeLines(base,*local,remote,choose);
                if(!merged){
                    if(!cancelled)QMessageBox::information(&dialog,"手动合并","分区结构变化或差异超限，请参照全文编辑草稿");
                    return;
                }
                seed=*merged;
                draft->setPlainText(QString::fromUtf8(seed));
                draft->document()->setModified(false);
                choice->setItemText(0,"采用逐处选择后的草稿（请审查）");
                choice->setCurrentIndex(0);pages->setCurrentWidget(draft);resolve->hide();
            });
        }
        layout->addWidget(new QLabel("手动编辑合并草稿会统一为 LF。应用将替换当前草稿，工程撤销恢复上次有效版本。"));
        auto buttons=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
        layout->addWidget(buttons);
        connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        connect(buttons->button(QDialogButtonBox::Apply),&QPushButton::clicked,&dialog,[&]{
            if(context()!=before || serial!=source->editGeneration()){dialog.reject();return;}
            auto result=seed;
            if(choice->currentIndex()==1)result=*local;
            else if(choice->currentIndex()==2)result=remote;
            else if(draft->document()->isModified()){
                result=draft->toPlainText().toUtf8();
                if(seed.startsWith("\xef\xbb\xbf"))result.prepend("\xef\xbb\xbf");
            }else if(!merged){QMessageBox::information(&dialog,"合并","请编辑草稿或明确选择一方");return;}
            if(ok(doc.mergeExternal(doc.revision(),remote,result))){
                source->sync(true);refresh();watch();dialog.accept();
            }else if(external.changedOnDisk()){dialog.reject();debounce.start();}
        });
        dialog.resize(920,640);
        dialog.exec();
    }
    else if(prompt.clickedButton()==copy)saveCopy();
    else statusBar()->showMessage("磁盘版本已变化，本地编辑尚未保存");
}
void PflWindow::saveCopy(){
    if(editing || path.isEmpty() || !resolveDraft())return;
    auto before=context();
    auto target=QFileDialog::getSaveFileName(this,"另存为新文件","副本.pfl","PFL (*.pfl *.pf)");
    if(target.isEmpty() || context()!=before || source->dirty())return;
    if(QFileInfo(target).suffix().isEmpty())target+=".pfl";
    const auto suffix=QFileInfo(target).suffix().toLower();
    if(suffix!="pf" && suffix!="pfl"){
        QMessageBox::warning(this,"另存为","请使用 .pfl 或 .pf 文件名");
        return;
    }
    if(ok(doc.saveAs(target))){
        path=QFileInfo(target).canonicalFilePath();
        bindProject();
    }
}
bool PflWindow::load(const QString &selected,bool create){
    if(editing)return false;
    const auto suffix=QFileInfo(selected).suffix().toLower();
    if(suffix!="pfl" && suffix!="pf"){
        QMessageBox::warning(this,"工程文件","请使用 .pfl 或 .pf 文件名");
        return false;
    }
    if(!resolveDraft())return false;
    auto errors=create?doc.create(selected):doc.open(selected);
    if(!errors.empty() && (create || !repairFile(selected))){
        if(create)ok(errors);
        statusBar()->showMessage("加载失败，当前显示上次有效版本");
        return false;
    }
    path=QFileInfo(selected).canonicalFilePath();
    bindProject();return true;
}
bool PflWindow::repairFile(const QString &file){
    QFile disk(file);
    if(!disk.open(QIODevice::ReadOnly)){QMessageBox::warning(this,"打开失败",disk.errorString());return false;}
    auto original=disk.read(text::maxBytes+1);
    if(disk.error()!=QFile::NoError || original.size()>text::maxBytes || !original.isValidUtf8() || original.contains(char(0))){
        QMessageBox::warning(this,"无法修复","读取失败、超过 16 MiB、非法 UTF-8 或含 NUL");
        return false;
    }
    disk.close();
    QDialog dialog(this);
    dialog.setWindowTitle("打开源码修复 · "+file);
    dialog.resize(960,660);
    QVBoxLayout layout(&dialog);
    layout.addWidget(new QLabel("仅编辑此文件。应用后切换工程，另行保存才会写入磁盘。可复制草稿。"));
    SourceEditor repair(doc);
    layout.addWidget(&repair);
    repair.startRepair(QFileInfo(file).canonicalFilePath(),original,epoch);
    auto before=context();
    repair.commit=[&]{if(context()==before && repair.apply())dialog.accept();};
    repair.discard=[&]{dialog.reject();};
    do {
        if(dialog.exec()==QDialog::Accepted)return true;
    }while(QMessageBox::question(this,"取消修复","放弃修复草稿？",QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes);
    return false;
}
QMainWindow *createPflWindow(const QString &path){
    auto window=std::make_unique<PflWindow>();
    if(!path.isEmpty() && !window->load(path,false))return nullptr;
    return window.release();
}
int PflWindow::checkEngine(){
    QTemporaryDir root;
    if(!root.isValid())return 2;
    QFile file(root.filePath("安装 检查.pfl"));
    const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-01T08:00\n[TASKS]\nT1 name=\"check\" type=wait duration=2h calendar=elapsed\n";
    if(!file.open(QIODevice::NewOnly|QIODevice::WriteOnly) || file.write(fixture)!=fixture.size())return 3;
    file.close();
    if(!load(file.fileName(),false))return 4;
    show();
    QString temp;
    bool started=false;
    connect(this,&PflWindow::scheduleStarted,this,[&]{
        temp=solver.temporaryPath();
        started=solver.pid()>0 && solver.pid()!=QCoreApplication::applicationPid() &&
            QFileInfo(solver.programPath()).canonicalPath()==QCoreApplication::applicationDirPath() &&
            QFileInfo::exists(temp);
    });
    connect(this,&PflWindow::scheduleFailed,this,[](const QString &error){
        fprintf(stderr,"planforge-cli: %s\n",error.toUtf8().constData());
        QApplication::exit(7);
    });
    connect(this,&PflWindow::scheduleFinished,this,[&]{
        bool original=file.open(QIODevice::ReadOnly) && file.readAll()==fixture;
        QApplication::exit(original && started && current && current->isComplete() && !QFileInfo::exists(temp)?0:5);
    });
    QTimer::singleShot(0,this,&PflWindow::solve);
    QTimer::singleShot(15000,this,[]{QApplication::exit(6);});
    return QApplication::exec();
}
int runPflWindow(const QString &path){
    std::unique_ptr<QMainWindow> window(createPflWindow(path));
    if(!window)return 1;
    window->show();
    return QApplication::exec();
}
}
