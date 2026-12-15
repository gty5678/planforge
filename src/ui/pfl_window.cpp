#include "pfl_window.h"
#include "pfl_forms.h"
#include "appearance.h"
#include "icons.h"
#include <QCalendarWidget>
#include <QCheckBox>
#include <QSplitter>
#include <QToolButton>
#include "task_tree.h"
#include <QMenuBar>
#include "pfl_history.h"
#include <QCryptographicHash>
#include <QFile>
#include <QSaveFile>
#include <QScrollBar>
#include <QLineEdit>
#include <QLabel>
#include <QFormLayout>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QTimeZone>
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
class TaskItem final:public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    int chartOrder=0;
    bool operator<(const QTreeWidgetItem &other) const override {
        auto *task=dynamic_cast<const TaskItem *>(&other);
        return task?chartOrder<task->chartOrder:QTreeWidgetItem::operator<(other);
    }
};

class PflWindow final:public QMainWindow {
    Q_OBJECT
signals:
    void scheduleStarted();
    void scheduleFinished();
private:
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
    QVector<std::function<void(QString)>> chartPreferences;
    QLabel *tradeLegend=new QLabel;
    QLineEdit *timelineFilter=new QLineEdit;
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
    QTreeWidget *timeline=new QTreeWidget;
    QCalendarWidget *crewMonth=new QCalendarWidget;
    QCheckBox *filterCrew=new QCheckBox("只显示所选日期");
    void filterIntervals(){
        auto day=crewMonth->selectedDate();
        for(int i=0;i<crewCalendar->topLevelItemCount();++i){
            auto *row=crewCalendar->topLevelItem(i);
            auto from=QDateTime::fromString(row->text(2),Qt::ISODate);
            auto to=QDateTime::fromString(row->text(3),Qt::ISODate);
            row->setHidden(filterCrew->isChecked() && (from.date()>day || to.addMSecs(-1).date()<day));
        }
    }
    QTreeWidget *records=new QTreeWidget;
    QAction *automatic=nullptr,*cancelAction=nullptr;
    std::shared_ptr<std::atomic_bool> cancel;
    std::optional<ScheduleResult> current;
    QMap<int,TaskItem *> taskRows;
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
        cancelAction->setEnabled(false);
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
        if(previous && same && previous->inputDigest==text::fingerprint(*input)){
            publish(*input,*previous);
            return;
        }
        if(previous && same){
            gantt->setPreparedData({});
            network->setPreparedData({});
            single->setPreparedData({});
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

        timeline->clear();
        for(const auto &e:result.timeline){
            QString quantity=e.quantity?QString::number(*e.quantity,'g',16)+" "+e.unit:QString();
            if(e.state)quantity+=*e.state?" 是":" 否";
            new QTreeWidgetItem(timeline,{text::timestamp(e.time),e.kind,e.source,QString::number(e.entityId),
                QString::number(e.taskId),quantity});
        }
        for(auto [id,issues]:result.conflicts.asKeyValueRange())for(const auto &issue:issues){
            QStringList blockers;
            for(auto other:issue.blockers)blockers<<QString::number(other);
            auto details=blockers.empty()?QString():"阻塞任务 "+blockers.join("、");
            if(issue.required)details+=" 需要 "+QString::number(*issue.required);
            if(issue.available)details+=" 可用 "+QString::number(*issue.available);
            new QTreeWidgetItem(timeline,{text::timestamp(issue.window.start),issue.code,issue.source,
                QString::number(issue.resourceId?issue.resourceId:issue.materialId),QString::number(id),details});
        }
        timelineFilter->textChanged(timelineFilter->text());
        if(crewCalendar->topLevelItemCount()){
            crewCalendar->sortItems(2,Qt::AscendingOrder);
            crewMonth->setSelectedDate(QDate::fromString(crewCalendar->topLevelItem(0)->text(2).left(10),Qt::ISODate));
        }
        filterIntervals();
        int order=0;
        for(const auto &row:prepared.rows())if(auto *task=taskRows.value(row.id))
            task->chartOrder=++order;
        auto scroll=rows->verticalScrollBar()->value();
        rows->sortItems(0,Qt::AscendingOrder);
        rows->verticalScrollBar()->setValue(scroll);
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
        emit scheduleFinished();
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
                cancelAction->setEnabled(false);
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
            cancelAction->setEnabled(false);
            try{
                publish(*input,worker->result());
            }catch(const std::exception &e){state->setText("排程失败");QMessageBox::warning(this,"排程失败",QString::fromUtf8(e.what()));}
        });
        cancelAction->setEnabled(true);
        state->setText("排程中…");
        emit scheduleStarted();
        worker->setFuture(QtConcurrent::run([input,token]() mutable {
            input->options.cancelRequested=token.get();
            return text::solve(*input);
        }));
    }
    void closeEvent(QCloseEvent *e) override {if(leave())e->accept();else e->ignore();}
public:
    ~PflWindow() override {if(cancel)cancel->store(true);}
    PflWindow(){
        setWindowIcon(applicationIcon());
        setStyleSheet(pythonApplicationStyle()+QStringLiteral(
            "QToolBar { background:#f4f6f8; border:none; spacing:5px; padding:4px; }"
            "QToolButton { background:white; border:1px solid #c5d0d8; border-radius:5px; padding:7px; }"
            "QToolButton:hover { background:#e2eff9; } QToolButton:checked { background:#cce5f7; }"
            "QToolButton:disabled { background:#eceff1; color:#9aa5ab; }"
            "QToolButton#primary { background:#2374ab; color:white; }"
            "QTreeWidget::item { min-height:26px; }"));
        setContentsMargins(12,6,12,8);
        tabs->setObjectName("contentTabs");
        setWindowTitle("Planforge");
        setCentralWidget(tabs);
        state->setObjectName("scheduleState");
        statusBar()->addPermanentWidget(state);
        rows->setObjectName("taskTree");
        resourcesView->setObjectName("resourceTree");
        resourcesView->setHeaderLabels({"编号","名称","类别","容量","技能","启用","备注"});
        rows->setAlternatingRowColors(true);
        rows->setUniformRowHeights(true);
        rows->setHeaderLabels({"编号","名称","工期（分钟）","开始","完成","原因","类型","工种","噪音","备注","班组","工序","状态","约束开始","作业面/通行","占用资源"});
        rows->setTreePosition(1);
        rows->header()->setSortIndicatorShown(false);
        rows->setExpandsOnDoubleClick(false);
        int visual=0;
        for(int logical:{1,6,11,8,7,10,2,14,15,13,3,4,5,9,12,0})
            rows->header()->moveSection(rows->header()->visualIndex(logical),visual++);
        for(int column:{3,4,13,14,15})rows->setColumnWidth(column,175);
        rows->setColumnWidth(1,225);
        rows->setColumnWidth(5,290);
        rows->setColumnWidth(8,68);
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
        auto *crewPage=new QSplitter;
        auto *left=new QWidget;
        auto *panel=new QVBoxLayout(left);
        panel->addWidget(crewMonth);
        panel->addWidget(filterCrew);
        panel->addStretch();
        crewPage->addWidget(left);
        crewPage->addWidget(crewCalendar);
        crewPage->setStretchFactor(1,1);
        tabs->addTab(crewPage,"班组工作区间");
        connect(filterCrew,&QCheckBox::toggled,this,[this]{filterIntervals();});
        connect(crewMonth,&QCalendarWidget::selectionChanged,this,[this]{filterIntervals();});
        timeline->setHeaderLabels({"时刻","事件或冲突","来源","资源 / 材料","任务","数量或阻塞详情"});
        timeline->setSortingEnabled(true);
        timeline->sortItems(0,Qt::AscendingOrder);
        for(int c:{0,1,2})timeline->setColumnWidth(c,190);
        auto *timePage=new QWidget;
        auto *timeLayout=new QVBoxLayout(timePage);
        auto *query=timelineFilter;
        query->setPlaceholderText("查询事件、任务、材料或阻塞原因");
        timeLayout->addWidget(query);
        timeLayout->addWidget(timeline);
        connect(query,&QLineEdit::textChanged,this,[this](const QString &needle){
            for(int i=0;i<timeline->topLevelItemCount();++i){
                auto *row=timeline->topLevelItem(i);
                QStringList fields;
                for(int c=0;c<timeline->columnCount();++c)fields<<row->text(c);
                row->setHidden(!fields.join(" ").contains(needle,Qt::CaseInsensitive));
            }
        });
        tabs->addTab(timePage,"现场时间线与冲突");
        auto *files=menuBar()->addMenu("文件");
        auto run=[this](auto action){
            auto rev=doc.revision();
            if(!doc.snapshot())return;
            action();
            if(doc.revision()!=rev)refresh();
        };
        auto *settings=menuBar()->addMenu("项目");
        settings->addAction("项目设置",this,[=,this]{run([this]{projectSettings(this,doc);});})->setObjectName("projectSettings");
        settings->addAction("项目日历",this,[=,this]{run([this]{calendarEditor(this,doc);});})->setObjectName("projectCalendar");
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
        auto *production=site->addAction("选中任务的生产率",this,[=,this]{
            if(auto *item=rows->currentItem())run([=,this]{taskSite(this,doc,item->data(0,Qt::UserRole).toInt());});
        });
        production->setEnabled(false);
        connect(rows,&QTreeWidget::currentItemChanged,this,[production](QTreeWidgetItem *item){
            production->setEnabled(item && item->text(0).startsWith('T') && !item->childCount());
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
        auto *help=menuBar()->addMenu("帮助");
        help->addAction("PFL 编辑与排程",this,[this]{
            QMessageBox::information(this,"PFL 工程",
                "先打开或新建工程。在项目菜单设置日历、资源和约束，双击任务或资源编辑。\n\n"
                "日期示例 2026-10-01，时刻示例 2026-10-01T08:30:15。班次用英文逗号分隔。"
                "项目日历优先于资源出勤设置。\n\n"
                "自动排程只更新内存结果。Ctrl+S 保存工程，设为基准才会写入计划基线。"
                "文件菜单中的结果与当前路径及输入绑定，结果历史菜单可归档输入快照。\n\n"
                "切换图表后用滚轮缩放，中键拖动。控制链表示本次排程的控制原因。");
        })->setShortcut(QKeySequence::HelpContents);
        auto *projectBar=addToolBar("工程");
        projectBar->setMovable(false);
        auto tool=[this](QToolBar *bar,QString key,QString icon){
            auto *action=findChild<QAction *>(key);
            action->setIcon(actionIcon(icon));
            bar->addAction(action);
        };
        projectBar->addWidget(new QLabel("项目工具"));
        tool(projectBar,"projectSettings","settings");
        tool(projectBar,"TRADES","palette");
        tool(projectBar,"PROCESSES","templates");
        tool(projectBar,"RESOURCES","resources");
        tool(projectBar,"PATH_SEGMENTS","workface");
        tool(projectBar,"projectCalendar","calendar");
        files->addAction("新建",this,[this]{choose(true);})->setShortcut(QKeySequence::New);
        files->addAction("打开",this,[this]{choose(false);})->setShortcut(QKeySequence::Open);
        auto *save=files->addAction("保存",this,[this]{
            if(!path.isEmpty() && ok(doc.save())){
                watch();
                setWindowTitle(QFileInfo(path).fileName()+" — Planforge");
            }
        });
        save->setShortcut(QKeySequence::Save);
        projectBar->addAction(save);
        files->addAction("另存为",this,[this]{saveCopy();})->setShortcut(QKeySequence::SaveAs);
        auto *menu=new QMenu(this);
        files->addAction("最近")->setMenu(menu);
        connect(menu,&QMenu::aboutToShow,this,[this,menu]{
            menu->clear();
            for(const auto &file:QSettings().value("recentPfl").toStringList())
                menu->addAction(file,this,[this,file]{if(leave())load(file,false);});
        });
        finishCard->setObjectName("projectFinish");

        projectBar->addAction("撤销",this,[this]{if(doc.undo())refresh();})->setShortcut(QKeySequence::Undo);
        projectBar->addAction("重做",this,[this]{if(doc.redo())refresh();})->setShortcut(QKeySequence::Redo);
        addToolBarBreak();
        auto *taskBar=addToolBar("任务");
        taskBar->setMovable(false);
        auto *bar=taskBar;
        depth->setRange(0,100);
        depth->setObjectName("taskDepth");
        depth->setSpecialValueText("全部层级");
        depth->setPrefix("层级 ");
        bar->addWidget(depth);
        connect(depth,&QSpinBox::valueChanged,this,[this]{applyDepth();});
        bar->addAction("应用层级",this,[this]{applyDepth();});
        bar->addAction(actionIcon("expand"),"展开",this,[this]{depth->setValue(0);applyDepth();});
        bar->addAction(actionIcon("collapse"),"收起",this,[this]{depth->setValue(1);applyDepth();});
        auto *search=new QLineEdit;
        search->setObjectName("taskSearch");
        search->setMaximumWidth(320);
        search->setPlaceholderText("任务名称 · 回车定位");
        bar->addWidget(search);
        connect(search,&QLineEdit::returnPressed,this,[=,this]{
            auto hits=rows->findItems(search->text(),Qt::MatchContains|Qt::MatchRecursive,1);
            if(!hits.isEmpty()){
                tabs->setCurrentWidget(rows);
                auto *hit=hits[(hits.indexOf(rows->currentItem())+1)%hits.size()];
                for(auto *ancestor=hit->parent();ancestor;ancestor=ancestor->parent())ancestor->setExpanded(true);
                rows->setCurrentItem(hit);
                rows->scrollToItem(rows->currentItem());
            }
        });
        bar->addAction(actionIcon("task_add"),"新增任务",this,[this]{
            auto *item=rows->currentItem();
            if(item && item->parent())editTask(0,item->parent()->data(0,Qt::UserRole).toInt());
            else editTask();
        });
        auto *child=bar->addAction(actionIcon("subtask_add"),"新增子项",this,[this]{
            if(auto *item=rows->currentItem())editTask(0,item->data(0,Qt::UserRole).toInt());
        });
        auto *remove=bar->addAction(actionIcon("delete"),"删除子树",this,[this]{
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
        bar->addAction("新增资源",this,[=,this]{run([this]{manage(this,doc,"RESOURCES","+");});});

        automatic=projectBar->addAction("自动排程");
        automatic->setCheckable(true);

        replan.setSingleShot(true);
        replan.setInterval(300);
        connect(&replan,&QTimer::timeout,this,[this]{
            if(QApplication::activeModalWidget()){replan.start();return;}
            solve();
        });
        connect(automatic,&QAction::toggled,this,[this](bool on){
            if(!path.isEmpty())QSettings().setValue(preferenceKey()+"autoPlan",on);
            if(on && !current)replan.start();else replan.stop();
        });
        cancelAction=projectBar->addAction("取消排程",this,[this]{if(cancel)cancel->store(true);replan.stop();cancelAction->setEnabled(false);state->setText(current?"已取消 · 保留有效方案":"已取消");});
        cancelAction->setEnabled(false);
        approveAction=projectBar->addAction("设为基准",this,[this]{if(current && ok(doc.approve(*current)))refresh();});
        auto *stretch=new QWidget;
        stretch->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
        projectBar->addWidget(stretch);
        auto *solveAction=projectBar->addAction(actionIcon("refresh","#ffffff"),"重新排程",this,[this]{solve();});
        auto *button=qobject_cast<QToolButton *>(projectBar->widgetForAction(solveAction));
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setObjectName("primary");
        projectBar->addWidget(finishCard);
        tool(taskBar,"DEPENDENCIES","relations");
        tool(taskBar,"constraints","overview");
        auto *split=bar->addAction(actionIcon("split"),"按作业面拆分",this,[=,this]{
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
        bar->addAction(actionIcon("template_add"),"应用模板",this,[this]{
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
            QDialog options(this);
            options.setWindowTitle("实例参数");
            QFormLayout layout(&options);
            QLineEdit label(initial);
            layout.addRow("实例名称",&label);
            QComboBox parent;
            parent.addItem("顶层",0);
            for(const auto &task:input->model.tasks)if(task.type!=ActivityType::Milestone)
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
            if(options.exec()!=QDialog::Accepted)return;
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
            prompt.setDetailedText(summary.join("\n"));
            if(prompt.exec()==QMessageBox::Ok){doc=std::move(draft);refresh();}
        });
        files->addAction("新增记录",this,[this]{editRecord(-1);});
        files->addAction("删除记录",this,[this]{
            auto index=records->indexOfTopLevelItem(records->currentItem());
            if(tabs->currentWidget()==records && index>=0 &&
                QMessageBox::question(this,"删除记录","确认删除当前记录？")==QMessageBox::Yes &&
                ok(doc.removeRecord(index)))refresh();
        });
        connect(records,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem *item){
            editRecord(records->indexOfTopLevelItem(item));
        });
        saveResult=files->addAction("保存结果",this,[this]{resultDialog(true);});
        files->addAction("打开结果",this,[this]{resultDialog(false);});
        exportAction=projectBar->addAction(actionIcon("export"),"导出 PNG",this,[this]{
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
        connect(tabs,&QTabWidget::currentChanged,this,[this,taskBar]{taskBar->setVisible(tabs->currentWidget()==rows);});
        for(auto *chart:QList<ChartView *>{gantt,network,single}){
            auto *controls=addToolBar(chart->objectName());
            controls->setMovable(false);
            chartPreferences.append(chartControls(controls,chart));
            if(chart==gantt){
                tradeLegend->setObjectName("tradeLegend");
                tradeLegend->setMinimumWidth(50);
                tradeLegend->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
                controls->addWidget(tradeLegend);
            }else controls->addWidget(new QLabel(chart==single?"□ 活动　虚线为完成后开始　红框为控制活动":
                "○ 事件　箭线为工作　红色为控制链"));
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

#include "pfl_window.moc"
