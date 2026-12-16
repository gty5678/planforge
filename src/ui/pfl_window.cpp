#include "pfl_window_p.h"
#include "task_dialog.h"
#include <cstdio>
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
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QProgressDialog>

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
bool PflWindow::leave(){
    if(!doc.dirty())return true;
    auto choice=QMessageBox::question(this,"未保存的修改","保存当前工程？",QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel);
    return choice==QMessageBox::Discard || (choice==QMessageBox::Save && ok(doc.save()));
}
void PflWindow::refresh(){
    ++generation;
    solver.cancel(SolverProcess::State::Stale);
    replan.stop();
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

    setWindowTitle(QFileInfo(path).fileName()+(doc.dirty()?" *":"")+" — Planforge");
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
        new QTreeWidgetItem(resourcesView,{text::resourceId(r),r.name,token(r.type),QString::number(r.capacity,'g',16),r.skills.join("、"),r.enabled?"是":"否",r.notes});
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
    else if(automatic->isChecked())replan.start();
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
bool PflWindow::migrate(const QString &source){
    auto tool=QFileDialog::getOpenFileName(this,"选择启用了旧库支持的 planforge-cli",QCoreApplication::applicationDirPath(),
                                          "Planforge CLI (planforge-cli planforge-cli.exe)");
    if(tool.isEmpty())return false;
    auto target=QFileDialog::getSaveFileName(this,"指定新的迁移目录",QFileInfo(source).absolutePath()+"/PFL");
    if(target.isEmpty())return false;
    QStringList args{"migrate-db",source,"--output",target,"--json"};
    auto run=[&](bool dry){
        QProcess process;
        process.start(tool,dry?args+QStringList{"--dry-run"}:args);
        if(!process.waitForStarted()){
            QMessageBox::warning(this,"迁移失败",process.errorString());
            return QJsonObject{};
        }
        QProgressDialog progress("正在校验旧工程…",{},0,0,this);
        progress.setWindowModality(Qt::WindowModal);
        progress.setCancelButton(nullptr);
        progress.setMinimumDuration(0);
        QEventLoop loop;
        connect(&process,&QProcess::finished,&loop,&QEventLoop::quit);
        if(process.state()!=QProcess::NotRunning)loop.exec();
        auto report=QJsonDocument::fromJson(process.readAllStandardOutput()).object();
        if(process.exitStatus()!=QProcess::NormalExit || process.exitCode()!=0 ||
           report["status"].toString()!=(dry?"dry_run":"migrated")){
            auto diagnostics=report["diagnostics"].toArray();
            auto message=diagnostics.isEmpty()?QString("请检查所选迁移工具"):diagnostics.first().toObject()["message"].toString();
            QMessageBox::warning(this,"迁移失败",message);
            return QJsonObject{};
        }
        return report;
    };
    auto preview=run(true);
    if(preview.isEmpty())return false;
    auto detail=QString("任务 %1，资源 %2，关系 %3。\n%4\n继续迁移到 %5？")
        .arg(preview["tasks"].toInt()).arg(preview["resources"].toInt()).arg(preview["dependencies"].toInt())
        .arg(preview["warning"].toString(),target);
    if(QMessageBox::question(this,"旧工程迁移",detail,QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)
        return false;
    if(run(false).isEmpty())return false;
    return load(QDir(target).filePath("project.pfl"),false);
}
void PflWindow::choose(bool create){
    const QString filter="PFL 工程 (*.pfl *.pf)";
    auto selected=create?QFileDialog::getSaveFileName(this,"新建工程","工程.pfl",filter):
                         QFileDialog::getOpenFileName(this,"打开工程",{},filter+";;迁移旧工程 (*.planforge *.db)");
    if(create && !selected.isEmpty() && QFileInfo(selected).suffix().isEmpty())selected+=".pfl";
    if(!selected.isEmpty() && leave())load(selected,create);
}
void PflWindow::editTask(int id,std::optional<int> parentId){
    const auto input=doc.snapshot();
    if(!input)return;
    TaskDialog::Options options;
    options.native=true;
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
    const auto revision=doc.revision();
    dialog.commit=[&]{
        if(revision!=doc.revision())return false;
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
    if(path.isEmpty())return;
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
        if(revision!=doc.revision()){dialog.reject();return;}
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
    if(!doc.dirty()){load(path,false);return;}
    QMessageBox prompt(QMessageBox::Warning,"磁盘文件已修改","本地修改尚未保存。",QMessageBox::NoButton,this);
    auto *keep=prompt.addButton("保留本地",QMessageBox::RejectRole);
    auto *reload=prompt.addButton("放弃本地并重新加载",QMessageBox::DestructiveRole);
    auto *copy=prompt.addButton("另存副本",QMessageBox::ActionRole);
    prompt.setDefaultButton(keep);
    prompt.exec();
    if(prompt.clickedButton()==reload)load(path,false);
    else if(prompt.clickedButton()==copy)saveCopy();
    else statusBar()->showMessage("磁盘版本已变化，本地编辑尚未保存");
}
void PflWindow::saveCopy(){
    if(path.isEmpty())return;
    auto target=QFileDialog::getSaveFileName(this,"另存为新文件","副本.pfl","PFL (*.pfl *.pf)");
    if(target.isEmpty())return;
    if(QFileInfo(target).suffix().isEmpty())target+=".pfl";
    const auto suffix=QFileInfo(target).suffix().toLower();
    if(suffix!="pf" && suffix!="pfl"){
        QMessageBox::warning(this,"另存为","请使用 .pfl 或 .pf 文件名");
        return;
    }
    if(ok(doc.saveAs(target))){
        path=QFileInfo(target).canonicalFilePath();
        watch();
        refresh();
    }
}
bool PflWindow::load(const QString &selected,bool create){
    const auto suffix=QFileInfo(selected).suffix().toLower();
    if(!create && (suffix=="planforge" || suffix=="db"))return migrate(selected);
    if(create && suffix!="pfl" && suffix!="pf"){
        QMessageBox::warning(this,"新建工程","请使用 .pfl 或 .pf 文件名");
        return false;
    }
    if(!ok(create?doc.create(selected):doc.open(selected))){
        statusBar()->showMessage("加载失败，当前显示上次有效版本");
        return false;
    }
    path=QFileInfo(selected).canonicalFilePath();
    watch();refresh();return true;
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
