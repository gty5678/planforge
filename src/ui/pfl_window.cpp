#include "pfl_window.h"
#include "pfl_forms.h"
#include "appearance.h"
#include "task_tree.h"
#include <QMenuBar>
#include "pfl_history.h"
#include <QCryptographicHash>
#include <QFile>
#include <QSaveFile>
#include <QScrollBar>
#include <QLineEdit>
#include <QLabel>
#include "task_dialog.h"
#include "charts/gantt_widget.h"
#include "charts/network_widget.h"
#include "planforge/text/project_document.h"
#include <QApplication>
#include <QCloseEvent>
#include <QFileDialog>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QMainWindow>
#include <QMessageBox>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolBar>
#include <QTreeWidget>
#include <QtConcurrentRun>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QPushButton>
#include <QRegularExpression>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QSettings>
#include <QMenu>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QProgressDialog>

namespace pf::ui {
namespace {
class PflWindow final:public QMainWindow {
    text::ProjectDocument doc;
    QString path;
    QFileSystemWatcher watcher;
    QTimer debounce,replan;
    QTreeWidget *resourcesView=new QTreeWidget;
    NetworkWidget *single=new NetworkWidget(nullptr,NetworkWidget::Style::SingleNode);
    QAction *approveAction=nullptr,*exportAction=nullptr,*saveResult=nullptr;
    QLabel *finishCard=new QLabel("尚未排程");
    QLabel *state=new QLabel("未排程");
    QString displayedPath;
    QSpinBox *depth=new QSpinBox;
    QString preferenceKey() const {
        return "projects/"+QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(),QCryptographicHash::Sha256).toHex())+"/";
    }
    void applyDepth(){
        if(depth->value()==0)rows->expandAll();
        else if(depth->value()==1)rows->collapseAll();
        else rows->expandToDepth(depth->value()-2);
        if(!path.isEmpty())QSettings().setValue(preferenceKey()+"depth",depth->value());
    }
    void updateActions(){
        approveAction->setEnabled(current.has_value());
        saveResult->setEnabled(current.has_value());
        exportAction->setEnabled(current && qobject_cast<ChartView *>(tabs->currentWidget()));
    }
    QTreeWidget *crewCalendar=new QTreeWidget;
    QTreeWidget *records=new QTreeWidget;
    QAction *automatic=nullptr;
    std::shared_ptr<std::atomic_bool> cancel;
    std::optional<ScheduleResult> current;
    QMap<int,QTreeWidgetItem *> taskRows;
    TaskTree *rows=new TaskTree;
    GanttWidget *gantt=new GanttWidget;
    NetworkWidget *network=new NetworkWidget;
    QTabWidget *tabs=new QTabWidget;
    bool ok(const QVector<text::Diagnostic> &errors){
        if(errors.isEmpty())return true;
        const auto &d=errors.first();
        QMessageBox::warning(this,"工程诊断",QString("%1 (%2,%3)\n%4").arg(d.at.file).arg(d.at.line).arg(d.at.column).arg(d.message));
        return false;
    }
    bool leave(){
        if(!doc.dirty())return true;
        auto choice=QMessageBox::question(this,"未保存的修改","保存当前工程？",QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel);
        return choice==QMessageBox::Discard || (choice==QMessageBox::Save && ok(doc.save()));
    }
    void refresh(){
        if(cancel)cancel->store(true);
        replan.stop();
        auto previous=std::move(current);
        current.reset();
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
        }
        int selected=same && rows->currentItem()?rows->currentItem()->data(0,Qt::UserRole).toInt():0;
        int scroll=same?rows->verticalScrollBar()->value():0;
        QSet<int> folded;
        if(same)for(auto [id,item]:taskRows.asKeyValueRange())
            if(item->childCount() && !item->isExpanded())folded.insert(id);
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
        auto ordered=input->model.tasks;
        std::sort(ordered.begin(),ordered.end(),[](const Activity &a,const Activity &b){
            return std::tie(a.sortOrder,a.id)<std::tie(b.sortOrder,b.id);
        });
        for(const auto &a:ordered){
            auto *item=new QTreeWidgetItem({text::activityId(a),a.name,QString::number(a.durationMinutes)});
            item->setData(0,Qt::UserRole,a.id);
            item->setText(6,token(a.type));
            item->setText(7,a.trade);
            item->setText(8,a.noisy?"是":"否");
            item->setText(9,a.notes);
            if(a.processTemplateId)item->setText(11,input->catalog.processes.value(*a.processTemplateId).name);
            item->setText(12,a.type==ActivityType::Milestone?token(a.eventStatus):text::executionName(a.execution.status));
            if(input->catalog.trades.contains(a.trade))item->setForeground(7,QColor(input->catalog.trades[a.trade].color));
            taskRows[a.id]=item;
        }
        for(const auto &a:ordered){
            if(a.parentId)taskRows[*a.parentId]->addChild(taskRows[a.id]);
            else rows->addTopLevelItem(taskRows[a.id]);
        }
        for(auto [id,item]:taskRows.asKeyValueRange())item->setExpanded(!folded.contains(id));
        if(!same)applyDepth();
        rows->setCurrentItem(taskRows.value(selected));
        rows->verticalScrollBar()->setValue(scroll);
        if(input->model.availableResources)for(const auto &r:*input->model.availableResources)
            new QTreeWidgetItem(resourcesView,{text::resourceId(r),r.name,token(r.type),QString::number(r.capacity,'g',16),r.skills.join("、"),r.enabled?"是":"否",r.notes});
        if(previous && same && previous->inputDigest==text::fingerprint(*input)){
            publish(*input,*previous);
            return;
        }
        finishCard->setText("暂无有效完工日期");
        state->setText(previous && same?"结果已过期":"未排程");
        for(auto *chart:QList<ChartView *>{gantt,network,single})chart->setEnabled(false);
        statusBar()->showMessage("双击任务或事件编辑设置。排程结果待更新");
        if(automatic->isChecked())replan.start();
    }
    void watch(){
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
    bool migrate(const QString &source){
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
    void choose(bool create){
        const QString filter="PFL 工程 (*.pfl *.pf)";
        auto selected=create?QFileDialog::getSaveFileName(this,"新建工程","工程.pfl",filter):
                             QFileDialog::getOpenFileName(this,"打开工程",{},filter+";;迁移旧工程 (*.planforge *.db)");
        if(create && !selected.isEmpty() && QFileInfo(selected).suffix().isEmpty())selected+=".pfl";
        if(!selected.isEmpty() && leave())load(selected,create);
    }
    void addEquipment(){
        if(path.isEmpty())return;
        bool accepted=false;
        auto id=QInputDialog::getInt(this,"新增","稳定编号",1,1,INT_MAX,1,&accepted);
        if(!accepted)return;
        auto name=QInputDialog::getText(this,"新增","名称",QLineEdit::Normal,{},&accepted);
        if(accepted && ok(doc.addEquipment(id,name)))refresh();
    }
    void editTask(int id=0,std::optional<int> parentId={}){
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
    void editRecord(int index){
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
    void externalChange(){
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
    void saveCopy(){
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
    void publish(const text::Input &input,const ScheduleResult &result){
        if(!result.publishable()){
            state->setText("排程失败 "+result.termination);
            return;
        }
        auto prepared=prepareCharts(input,result);

        if(result.inputDigest!=text::fingerprint(input))return;
        crewCalendar->clear();

        for(const auto &a:input.model.tasks){
            auto *item=taskRows[a.id];
            auto span=result.dates.value(a.id);
            item->setText(3,text::timestamp(span.start));
            item->setText(4,text::timestamp(span.finish));
            item->setText(5,result.pending.value(a.id,result.reasons.value(a.id)));
            if(a.execution.actualCrewId)for(const auto &part:a.execution.actualWorkIntervals)
                new QTreeWidgetItem(crewCalendar,{"C"+QString::number(*a.execution.actualCrewId),a.name,text::timestamp(part.start),text::timestamp(part.finish),"实际"});
            if(result.crewAssignments.contains(a.id)){
                auto crew="C"+QString::number(result.crewAssignments[a.id]);
                item->setText(10,crew);
                for(const auto &part:result.productiveIntervals.value(a.id))
                    new QTreeWidgetItem(crewCalendar,{crew,a.name,text::timestamp(part.start),text::timestamp(part.finish),"排程"});
            }
        }

        gantt->setPreparedData(prepared);
        network->setPreparedData(prepared);
        single->setPreparedData(prepared);
        for(auto *chart:QList<ChartView *>{gantt,network,single})chart->setEnabled(true);
        current=result;
        updateActions();
        auto finish=result.isComplete()?result.objectives.finish:result.objectives.subsetFinish;
        QString label=result.isComplete()?"计划完工  ":"已排部分完成  ";
        label+=finish.isValid()?text::timestamp(finish):"—";
        if(result.isComplete() && result.objectives.lateDays)
            label+=QString("   延期 %1 天").arg(*result.objectives.lateDays);
        finishCard->setText(label);
        state->setText(result.isComplete()?"完整方案":QString("部分方案 · %1 项待排").arg(result.pendingTaskIds.size()));
        statusBar()->showMessage(result.termination);
    }
    void resultDialog(bool save){
        if(path.isEmpty() || (save && !current))return;
        auto rev=doc.revision();
        auto target=save?QFileDialog::getSaveFileName(this,"保存结果",path+".result.json","JSON (*.json)"):
                         QFileDialog::getOpenFileName(this,"打开结果",path+".result.json","JSON (*.json)");
        if(target.isEmpty() || rev!=doc.revision() || QFileInfo(target)==QFileInfo(path))return;
        try{
            if(save){
                QSaveFile file(target);
                auto bytes=text::resultFile(*current,path);
                if(!file.open(QIODevice::WriteOnly) || file.write(bytes)!=bytes.size() || !file.commit())
                    QMessageBox::warning(this,"保存失败",file.errorString());
            }else{
                QFile file(target);
                if(!file.open(QIODevice::ReadOnly)){QMessageBox::warning(this,"读取失败",file.errorString());return;}
                auto input=*doc.snapshot();
                auto result=text::readResult(file.readAll(),input,path);
                if(cancel)cancel->store(true);
                replan.stop();
                publish(input,result);
            }
        }catch(const std::exception &e){QMessageBox::warning(this,"结果文件",QString::fromUtf8(e.what()));}
    }
    void solve(){
        replan.stop();
        auto input=doc.snapshot();
        if(!input)return;
        auto revision=doc.revision();
        if(cancel)cancel->store(true);
        cancel=std::make_shared<std::atomic_bool>(false);
        auto token=cancel;
        auto *worker=new QFutureWatcher<ScheduleResult>(this);
        connect(worker,&QFutureWatcherBase::finished,this,[this,worker,revision,input,token]{
            worker->deleteLater();
            if(doc.revision()!=revision || token->load())return;
            try{
                publish(*input,worker->result());
            }catch(const std::exception &e){QMessageBox::warning(this,"排程失败",QString::fromUtf8(e.what()));}
        });
        state->setText("排程中…");
        worker->setFuture(QtConcurrent::run([input,token]() mutable {
            input->options.cancelRequested=token.get();
            return text::solve(*input);
        }));
    }
    void closeEvent(QCloseEvent *e) override {if(leave())e->accept();else e->ignore();}
public:
    ~PflWindow() override {if(cancel)cancel->store(true);}
    PflWindow(){
        setStyleSheet(pythonApplicationStyle());
        setWindowTitle("Planforge");
        setCentralWidget(tabs);
        state->setObjectName("scheduleState");
        statusBar()->addPermanentWidget(state);
        rows->setObjectName("taskTree");
        resourcesView->setObjectName("resourceTree");
        resourcesView->setHeaderLabels({"编号","名称","类别","容量","技能","启用","备注"});
        rows->setAlternatingRowColors(true);
        rows->setUniformRowHeights(true);
        rows->setHeaderLabels({"编号","名称","工期（分钟）","开始","完成","原因","类型","工种","噪音","备注","班组","工序","状态"});
        for(int column:{1,3,4})rows->setColumnWidth(column,175);
        crewCalendar->setHeaderLabels({"班组","任务","开始","结束","来源"});
        crewCalendar->setSortingEnabled(true);
        for(int column:{1,2,3})crewCalendar->setColumnWidth(column,190);
        tabs->addTab(rows,"任务");
        tabs->addTab(gantt,"横道图");
        tabs->addTab(network,"双代号时标网络图");
        tabs->addTab(single,"单代号时标网络图");
        tabs->addTab(resourcesView,"施工资源");
        gantt->setObjectName("gantt");
        network->setObjectName("doubleArrow");
        single->setObjectName("singleNode");
        records->setHeaderLabels({"分区","字段"});
        records->setColumnWidth(0,220);
        tabs->addTab(records,"工程记录");
        tabs->addTab(crewCalendar,"班组工作区间");
        auto run=[this](auto action){
            auto rev=doc.revision();
            if(!doc.snapshot())return;
            action();
            if(doc.revision()!=rev)refresh();
        };
        auto *settings=menuBar()->addMenu("项目");
        settings->addAction("项目设置",this,[=,this]{run([this]{projectSettings(this,doc);});});
        settings->addAction("项目日历",this,[=,this]{run([this]{calendarEditor(this,doc);});});
        auto group=[=,this](QMenu *menu,QList<QPair<QString,QString>> items){
            for(auto [title,key]:items)menu->addAction(title,this,[=,this]{
                run([=,this]{manage(this,doc,key);});
            })->setObjectName(key);
        };
        settings->addAction("约束总览",this,[=,this]{run([this]{overview(this,doc);});})->setObjectName("constraints");
        group(settings,{{"工种与颜色","TRADES"},{"施工资源","RESOURCES"},{"约束关系","DEPENDENCIES"}});
        group(menuBar()->addMenu("工序模板"),{{"工序库","PROCESSES"},{"工序衔接","PROCESS_LINKS"},
            {"模板步骤","WORK_STEPS"},{"步骤关系","STEP_LINKS"}});
        group(menuBar()->addMenu("路径与空间"),{{"路径节点","PATH_NODES"},{"通行路段","PATH_SEGMENTS"},
            {"运输路线","ROUTES"},{"路线步骤","ROUTE_STEPS"},{"空间状态","SPACE_STATE"},
            {"空间前提","SPACE_CONDITIONS"},{"完成效果","SPACE_EFFECTS"}});
        auto *site=menuBar()->addMenu("现场");
        site->addAction("选中任务的生产率",this,[=,this]{
            if(auto *item=rows->currentItem())run([=,this]{taskSite(this,doc,item->data(0,Qt::UserRole).toInt());});
        });
        group(site,{{"施工实绩","ACTUALS"},{"实际工作区间","ACTUAL_WORK"},{"资源需求","REQUIREMENTS"},
            {"实际占用","ACTUAL_OCCUPANCY"},{"材料库存","MATERIALS"},{"材料需求","MATERIAL_DEMANDS"},
            {"到货","DELIVERIES"},{"实际消耗","ACTUAL_CONSUMPTION"}});
        auto *history=menuBar()->addMenu("结果历史");
        auto *archive=history->addAction("归档当前快照",this,[this]{
            auto rev=doc.revision();
            if(!current)return;
            auto file=QFileDialog::getSaveFileName(this,"归档当前快照",path+".history.json","JSON (*.json)");
            if(!current || rev!=doc.revision() || file.isEmpty() || QFileInfo(file)==QFileInfo(path))return;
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
        auto *bar=addToolBar("工程");
        bar->addAction("新建",this,[this]{choose(true);})->setShortcut(QKeySequence::New);
        bar->addAction("打开",this,[this]{choose(false);})->setShortcut(QKeySequence::Open);
        bar->addAction("保存",this,[this]{
            if(!path.isEmpty() && ok(doc.save())){
                watch();
                setWindowTitle(QFileInfo(path).fileName()+" — Planforge");
            }
        })->setShortcut(QKeySequence::Save);
        bar->addAction("另存为",this,[this]{saveCopy();})->setShortcut(QKeySequence::SaveAs);
        auto *menu=new QMenu(this);
        bar->addAction("最近")->setMenu(menu);
        connect(menu,&QMenu::aboutToShow,this,[this,menu]{
            menu->clear();
            for(const auto &file:QSettings().value("recentPfl").toStringList())
                menu->addAction(file,this,[this,file]{if(leave())load(file,false);});
        });
        finishCard->setObjectName("projectFinish");
        bar->addWidget(finishCard);
        bar->addAction("撤销",this,[this]{if(doc.undo())refresh();})->setShortcut(QKeySequence::Undo);
        bar->addAction("重做",this,[this]{if(doc.redo())refresh();})->setShortcut(QKeySequence::Redo);
        addToolBarBreak();
        bar=addToolBar("任务");
        depth->setRange(0,100);
        depth->setObjectName("taskDepth");
        depth->setSpecialValueText("全部层级");
        depth->setPrefix("层级 ");
        bar->addWidget(depth);
        connect(depth,&QSpinBox::valueChanged,this,[this]{applyDepth();});
        bar->addAction("应用层级",this,[this]{applyDepth();});
        bar->addAction("展开",this,[this]{depth->setValue(0);applyDepth();});
        bar->addAction("收起",this,[this]{depth->setValue(1);applyDepth();});
        auto *search=new QLineEdit;
        search->setPlaceholderText("任务名称 · 回车定位");
        bar->addWidget(search);
        connect(search,&QLineEdit::returnPressed,this,[=,this]{
            auto hits=rows->findItems(search->text(),Qt::MatchContains|Qt::MatchRecursive,1);
            if(!hits.isEmpty()){
                tabs->setCurrentWidget(rows);
                rows->setCurrentItem(hits[(hits.indexOf(rows->currentItem())+1)%hits.size()]);
                rows->scrollToItem(rows->currentItem());
            }
        });
        bar->addAction("新增任务",this,[this]{
            auto *item=rows->currentItem();
            if(item && item->parent())editTask(0,item->parent()->data(0,Qt::UserRole).toInt());
            else editTask();
        });
        auto *child=bar->addAction("新增子项",this,[this]{
            if(auto *item=rows->currentItem())editTask(0,item->data(0,Qt::UserRole).toInt());
        });
        auto *remove=bar->addAction("删除子树",this,[this]{
            if(!rows->currentItem())return;
            auto rev=doc.revision();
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
                    ok(doc.applyChanges(rev,changes)))refresh();
        });
        child->setEnabled(false);
        remove->setEnabled(false);
        rows->moveRequested=[this](int id,auto parent,auto before){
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
        bar->addAction("新增设备",this,[this]{addEquipment();});
        bar->addAction("重新排程",this,[this]{solve();});
        automatic=bar->addAction("自动排程");
        automatic->setCheckable(true);

        replan.setSingleShot(true);
        replan.setInterval(300);
        connect(&replan,&QTimer::timeout,this,[this]{solve();});
        connect(automatic,&QAction::toggled,this,[this](bool on){
            if(!path.isEmpty())QSettings().setValue(preferenceKey()+"autoPlan",on);
            if(on && !current)replan.start();else replan.stop();
        });
        bar->addAction("取消排程",this,[this]{if(cancel)cancel->store(true);replan.stop();state->setText(current?"已取消 · 保留有效方案":"已取消");});
        approveAction=bar->addAction("设为基准",this,[this]{if(current && ok(doc.approve(*current)))refresh();});
        addToolBarBreak();
        bar=addToolBar("编辑");
        auto *split=bar->addAction("按作业面拆分",this,[=,this]{
            if(auto *item=rows->currentItem())run([=,this]{splitFaces(this,doc,item->data(0,Qt::UserRole).toInt());});
        });
        auto *flow=bar->addAction("作业面流水",this,[=,this]{
            if(auto *item=rows->currentItem())run([=,this]{flowFaces(this,doc,item->data(0,Qt::UserRole).toInt());});
        });
        split->setEnabled(false);
        flow->setEnabled(false);
        connect(rows,&QTreeWidget::currentItemChanged,this,[split,flow](QTreeWidgetItem *item){
            split->setEnabled(item && item->text(0).startsWith('T'));
            flow->setEnabled(item && item->childCount());
        });
        bar->addAction("应用模板",this,[this]{
            auto input=doc.snapshot();
            if(!input)return;
            QMap<QString,QPair<int,bool>> choices;
            for(const auto &p:input->catalog.processes)choices[QString("作业 %1 %2").arg(p.id).arg(p.name)]={p.id,false};
            for(const auto &r:input->catalog.routes)choices[QString("路线 %1 %2").arg(r.id).arg(r.name)]={r.id,true};
            if(choices.empty()){QMessageBox::information(this,"应用模板","请先在工序模板或路径与空间菜单定义作业或路线");return;}
            auto selected=QInputDialog::getItem(this,"应用模板","模板",choices.keys(),0,false);
            if(selected.isEmpty())return;
            auto [id,route]=choices[selected];
            auto initial=route?input->catalog.routes[id].name:input->catalog.processes[id].name;
            auto name=QInputDialog::getText(this,"应用模板","实例名称",QLineEdit::Normal,initial);
            if(name.trimmed().isEmpty())return;
            auto draft=doc;
            if(!ok(draft.instantiate(id,route,name)))return;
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
            prompt.setDetailedText(summary.join("\n"));
            if(prompt.exec()==QMessageBox::Ok){doc=std::move(draft);refresh();}
        });
        bar->addAction("新增记录",this,[this]{editRecord(-1);});
        bar->addAction("删除记录",this,[this]{
            auto index=records->indexOfTopLevelItem(records->currentItem());
            if(tabs->currentWidget()==records && index>=0 &&
                QMessageBox::question(this,"删除记录","确认删除当前记录？")==QMessageBox::Yes &&
                ok(doc.removeRecord(index)))refresh();
        });
        connect(records,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem *item){
            editRecord(records->indexOfTopLevelItem(item));
        });
        saveResult=bar->addAction("保存结果",this,[this]{resultDialog(true);});
        bar->addAction("打开结果",this,[this]{resultDialog(false);});
        exportAction=bar->addAction("导出 PNG",this,[this]{
            if(!current)return;
            auto file=QFileDialog::getSaveFileName(this,"导出图表","排程.png","PNG (*.png)");
            if(file.isEmpty() || !current || QFileInfo(file)==QFileInfo(path))return;
            try{
                if(tabs->currentWidget()==single)single->exportFullImage(file);
                else if(tabs->currentWidget()==network)network->exportFullImage(file);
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
            run([=,this]{manage(this,doc,"RESOURCES",item->text(0));});
        });
        for(auto *chart:QList<ChartView *>{gantt,network,single}){
            auto *controls=addToolBar(chart->objectName());
            chartControls(controls,chart);
            controls->hide();
            connect(tabs,&QTabWidget::currentChanged,this,[=,this]{
                controls->setVisible(tabs->currentWidget()==chart);
                updateActions();
            });
        }
        updateActions();
        debounce.setSingleShot(true);
        debounce.setInterval(250);
        connect(&watcher,&QFileSystemWatcher::fileChanged,this,[this]{debounce.start();});
        connect(&watcher,&QFileSystemWatcher::directoryChanged,this,[this]{debounce.start();});
        connect(&debounce,&QTimer::timeout,this,[this]{externalChange();});
        resize(1250,750);
    }
    bool load(const QString &selected,bool create){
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
};
}
QMainWindow *createPflWindow(const QString &path){
    auto window=std::make_unique<PflWindow>();
    if(!path.isEmpty() && !window->load(path,false))return nullptr;
    return window.release();
}
int runPflWindow(const QString &path){
    std::unique_ptr<QMainWindow> window(createPflWindow(path));
    if(!window)return 1;
    window->show();
    return QApplication::exec();
}
}
