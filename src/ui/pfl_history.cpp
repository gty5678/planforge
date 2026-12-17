#include <QHeaderView>
#include <QTableWidget>
#include <QPlainTextEdit>
#include <QFileDialog>
#include "pfl_history.h"
#include "pfl_tools.h"
#include "pfl_analysis.h"
#include "pfl_solver_process.h"
#include "pfl_charts.h"
#include <QDialog>
#include <QFile>
#include <QJsonDocument>
#include <QLabel>
#include <QTemporaryFile>
#include <QDir>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QUuid>
#include "planforge/text/project_document.h"
#include <QTabWidget>
#include <QVBoxLayout>

namespace pf::ui {
// The embedded source stays bound to the saved envelope even if the archive moves.
void archiveResult(QString file,const QByteArray &bytes,const ScheduleResult &result,QString path){
    if(QFileInfo::exists(file) || QFileInfo(file)==QFileInfo(path))
        throw std::runtime_error("归档目标已存在，请选择新名称");
    auto envelope=QJsonDocument::fromJson(text::resultFile(result,path)).object();
    auto content=QJsonDocument(QJsonObject{{"pfl_base64",QString::fromLatin1(bytes.toBase64())},
        {"result",envelope}}).toJson();
    QTemporaryFile output(file+".XXXXXX");
    if(!output.open() || output.write(content)!=content.size() || !output.flush() || !output.rename(file))
        throw std::runtime_error(output.errorString().toStdString());
    output.setAutoRemove(false);
}
Archive readArchive(QString file){
    auto content=text::readBounded(file,text::archiveLimit);
    auto archive=text::readEnvelope(content);
    auto bytes=text::decodeBounded(archive["pfl_base64"].toString(),text::maxBytes);
    auto envelope=archive["result"].toObject();
    auto source=envelope["source"].toString();
    auto parsed=text::parse(bytes,source);
    if(!parsed.input || source.isEmpty())throw std::invalid_argument("归档缺少有效工程快照");
    auto result=text::readResult(QJsonDocument(envelope).toJson(),*parsed.input,source);
    return {source,*parsed.input,result,bytes,text::sha256(content)};
}
namespace {
// The dialog owns the event loop. Workers capture values only, never widgets or documents.
struct ArchiveLoad {
    QList<Archive> records;
    QString error;
    std::unique_ptr<QThread> thread;
    explicit ArchiveLoad(QStringList files){
        thread.reset(QThread::create([this,files]{
            try{
                for(const auto &file:files){
                    if(QThread::currentThread()->isInterruptionRequested())return;
                    records.append(readArchive(file));
                }
            }catch(const std::exception &e){error=QString::fromUtf8(e.what());}
            catch(...){error="历史读取异常";}
        }));
    }
    ~ArchiveLoad(){
        thread->requestInterruption();
        thread->wait();
    }
};
QList<Archive> loadArchives(QWidget *parent,const QStringList &files){
    ArchiveLoad load(files);
    QDialog progress(parent);
    progress.setWindowTitle("读取历史中…");
    auto *cancel=new QPushButton("取消");
    (new QVBoxLayout(&progress))->addWidget(cancel);
    QObject::connect(cancel,&QPushButton::clicked,&progress,&QDialog::reject);
    QObject::connect(load.thread.get(),&QThread::finished,&progress,&QDialog::accept,Qt::QueuedConnection);
    load.thread->start();
    if(progress.exec()!=QDialog::Accepted)return {};
    if(!load.error.isEmpty())throw std::runtime_error(load.error.toStdString());
    return std::move(load.records);
}
}
void viewArchive(QWidget *parent,QString file){
    ArchiveLoad load({file});
    ChartPages pages;
    QDialog dialog(parent);
    dialog.setWindowTitle("只读历史");
    auto *layout=new QVBoxLayout(&dialog);
    auto *info=new QLabel("读取历史中…");
    info->setTextFormat(Qt::PlainText);
    layout->addWidget(info);
    auto *tabs=new QTabWidget;
    layout->addWidget(tabs);
    auto *gantt=new GanttWidget;
    auto *dual=new NetworkWidget;
    auto *single=new NetworkWidget(nullptr,NetworkWidget::Style::SingleNode);
    tabs->addTab(gantt,"横道图");
    tabs->addTab(dual,"双代号");
    tabs->addTab(single,"单代号");
    auto *analysis=new QTreeWidget;
    SolverProcess presenter;
    QObject::connect(tabs,&QTabWidget::currentChanged,&dialog,[&]{pages.ensure(tabs->currentWidget());});
    tabs->setEnabled(false);
    QObject::connect(load.thread.get(),&QThread::finished,&dialog,[&]{
        if(!load.error.isEmpty()){info->setText(load.error);return;}
        const auto &record=load.records.first();
        dialog.setWindowTitle("只读历史 · "+record.input.name);
        info->setText(record.source+(record.result.isComplete()?" · 完整方案":" · 部分方案"));
        presenter.submit({record.source,0,0,record.raw,record.input,record.result},
        [&](const auto &,const ScheduleResult &validated,const text::Presentation &view,QString error){
            if(!error.isEmpty()){info->setText(error);return;}
            auto prepared=prepareCharts(load.records.first().input,validated,view.chain);
            pages.publish(std::move(prepared),gantt,dual,single,tabs->currentWidget());
            populateAnalysis(analysis,view.report,validated);
            tabs->setEnabled(true);
        });
    },Qt::QueuedConnection);
    load.thread->start();
    tabs->addTab(analysis,"只读分析");
    dialog.resize(1150,730);
    dialog.exec();
}

QStringList archiveSummary(const ScheduleResult &r){
    const auto &v=r.objectives;
    auto finish=r.isComplete()?v.finish:v.subsetFinish;
    return {r.isComplete()?"完整":"部分",finish.isValid()?text::timestamp(finish):"不适用",
        v.lateDays?QString::number(*v.lateDays):"不适用",QString::number(r.pendingTaskIds.size()),
        v.crewChanges?QString::number(*v.crewChanges):"不适用"};
}
void compareArchives(QWidget *parent,const Archive &a,const Archive &b){
    if(a.source!=b.source)throw std::invalid_argument("工程来源不同，无法可靠匹配活动");
    QDialog dialog(parent);
    dialog.setWindowTitle("只读对比 · 同一来源，编号或名称冲突需人工核对");
    auto *layout=new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel("方案 / 完工或部分完成 / 延期天数 / 待排 / 班组变化"));
    for(const auto *r:{&a.result,&b.result})layout->addWidget(new QLabel(archiveSummary(*r).join("   /   ")));
    auto *tree=new QTreeWidget;
    tree->setHeaderLabels({"编号","活动","状态","第一次日期与班组","第二次日期与班组"});
    layout->addWidget(tree);
    QMap<int,Activity> left,right;
    QSet<int> ids;
    for(auto t:a.input.model.tasks){left[t.id]=t;ids.insert(t.id);}
    for(auto t:b.input.model.tasks){right[t.id]=t;ids.insert(t.id);}
    auto span=[](const ScheduleResult &r,int id){
        if(r.pendingTaskIds.contains(id))return QString("待排");
        if(!r.dates.contains(id))return QString("不适用");
        auto dates=r.dates[id];
        return text::timestamp(dates.start)+" → "+text::timestamp(dates.finish)+
            (r.crewAssignments.contains(id)?"  C"+QString::number(r.crewAssignments[id]):QString());
    };
    auto ordered=ids.values();std::sort(ordered.begin(),ordered.end());
    for(int id:ordered){
        auto x=left.value(id),y=right.value(id);
        auto key=text::activityId(left.contains(id)?x:y);
        auto match=text::matchTask(left.contains(id)?&x:nullptr,right.contains(id)?&y:nullptr);
        if(!match.compatible()){
            auto name=!left.contains(id)?y.name:!right.contains(id)?x.name:x.name+" → "+y.name;
            auto status=match.kind==text::TaskMatch::Uncertain?"身份不确定 · "+match.reason:match.reason;
            new QTreeWidgetItem(tree,{key,name,status});
        }else{
            auto before=span(a.result,id),after=span(b.result,id);
            if(match.kind==text::TaskMatch::Changed || before!=after)
                new QTreeWidgetItem(tree,{key,x.name,match.reason,before,after});
        }
    }
    for(int i=0;i<5;++i)tree->resizeColumnToContents(i);
    dialog.resize(1080,550);dialog.exec();
}
class ArchiveScan final:public QThread {
    Q_OBJECT
    const QStringList paths;
public:
    explicit ArchiveScan(QStringList files):paths(std::move(files)){}
signals:
    void scanned(int index,QStringList summary);
private:
    void run() override {
        for(int i=0;i<paths.size() && !isInterruptionRequested();++i){
            QStringList summary;
            try{summary=archiveSummary(readArchive(paths[i]).result);}
            catch(const std::exception &e){summary<<"无效"<<QString::fromUtf8(e.what());}
            catch(...){summary<<"无效"<<"归档读取异常";}
            emit scanned(i,summary);
        }
    }
};

void browseHistory(QWidget *parent,text::ProjectDocument &doc,QString path,const std::optional<ScheduleResult> &current){
    QDir dir(path+".results");
    QDialog dialog(parent);
    dialog.setWindowTitle("结果历史 · "+QFileInfo(path).fileName());
    auto *layout=new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(dir.absolutePath()));
    auto *tree=new QTreeWidget;
    tree->setObjectName("archives");
    tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree->setHeaderLabels({"名称","归档时间","状态","完工 / 部分完成","延期天","待排","班组变化"});
    layout->addWidget(tree);
    // One scan at a time. Only verified summary strings cross back to the dialog.
    std::unique_ptr<ArchiveScan> scan;
    quint64 generation=0;
    auto stopScan=[&]{
        ++generation;
        if(scan){
            scan->requestInterruption();
            scan->wait();
            scan.reset();
        }
    };
    auto reload=[&]{
        stopScan();
        QStringList paths;
        tree->clear();
        dir.refresh();
        for(auto file:dir.entryInfoList({"*.history.json"},QDir::Files|QDir::NoSymLinks,QDir::Time)){
            QStringList cells{file.fileName().chopped(13),file.lastModified().toString("yyyy-MM-dd HH:mm:ss")};
            paths<<file.absoluteFilePath();
            cells<<"待校验";
            auto *row=new QTreeWidgetItem(tree,cells);
            row->setData(0,Qt::UserRole,file.absoluteFilePath());
        }
        for(int i=0;i<3;++i)tree->resizeColumnToContents(i);
        scan=std::make_unique<ArchiveScan>(std::move(paths));
        QObject::connect(scan.get(),&ArchiveScan::scanned,tree,[tree,epoch=generation,&generation](int i,QStringList summary){
            if(epoch!=generation)return;
            auto *row=tree->topLevelItem(i);
            if(!row)return;
            for(int col=0;col<summary.size();++col)row->setText(2+col,summary[col]);
            if(i+1==tree->topLevelItemCount())
                for(int col=2;col<7;++col)tree->resizeColumnToContents(col);
        },Qt::QueuedConnection);
        scan->start();
    };
    auto *tools=new QHBoxLayout;
    layout->addLayout(tools);
    auto action=[&](QString title,int count,auto fn){
        auto *button=new QPushButton(title);
        tools->addWidget(button);
        QObject::connect(button,&QPushButton::clicked,&dialog,[&,count,fn]{
            QStringList files;
            for(int i=tree->topLevelItemCount()-1;i>=0;--i){
                auto *item=tree->topLevelItem(i);
                if(item->isSelected())files<<item->data(0,Qt::UserRole).toString();
            }
            if(count && files.size()!=count){QMessageBox::information(&dialog,"结果历史",QString("请选择 %1 条记录").arg(count));return;}
            try{fn(files);}
            catch(const std::exception &e){QMessageBox::warning(&dialog,"结果历史",QString::fromUtf8(e.what()));}
        });
        return button;
    };
    action("归档当前",0,[&](QStringList){
        if(!current || current->inputDigest!=text::fingerprint(*doc.snapshot()))throw std::invalid_argument("当前结果已失效");
        if(!QDir().mkpath(dir.absolutePath()))throw std::runtime_error("无法创建历史目录");
        auto name=QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-")+QUuid::createUuid().toString(QUuid::Id128).left(8);
        archiveResult(dir.filePath(name+".history.json"),doc.bytes(),*current,path);
        reload();
    })->setEnabled(current.has_value());
    action("只读打开",1,[&](QStringList files){viewArchive(&dialog,files.first());});
    action("对比两次",2,[&](QStringList files){
        auto pair=loadArchives(&dialog,files);
        if(pair.size()==2)compareArchives(&dialog,pair.first(),pair.last());
    });
    action("重命名",1,[&](QStringList files){
        readArchive(files.first());
        auto name=QInputDialog::getText(&dialog,"重命名","历史名称").trimmed();
        if(name.isEmpty())return;
        if(name.contains('/') || name.contains('\\') || name.contains(':') ||
           !QFile::rename(files.first(),dir.filePath(name+".history.json")))throw std::runtime_error("名称无效或已存在");
        reload();
    });
    action("删除",1,[&](QStringList files){
        readArchive(files.first());
        if(QMessageBox::warning(&dialog,"删除历史","永久删除 "+QFileInfo(files.first()).fileName()+"？",
            QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
        if(!QFile::remove(files.first()))throw std::runtime_error("删除失败");
        reload();
    });
    action("批准为基准",1,[&](QStringList files){
        auto rev=doc.revision();
        auto loaded=loadArchives(&dialog,files);
        if(loaded.isEmpty() || doc.revision()!=rev || doc.filePath()!=path)return;
        const auto &record=loaded.first();
        auto draft=doc;
        QStringList preview;
        auto errors=draft.importBaseline(record.source,record.input,record.result,preview);
        if(!errors.empty())throw std::runtime_error((errors.first().message+"\n"+preview.join("\n")).toStdString());
        QMessageBox prompt(QMessageBox::Question,"批准基准",preview.first()+"\n确认更新稳定性基准？",
                           QMessageBox::Yes|QMessageBox::Cancel,&dialog);
        prompt.setDefaultButton(QMessageBox::Cancel);
        previewDiff(prompt,doc.bytes(),draft.bytes(),preview);
        if(prompt.exec()!=QMessageBox::Yes || doc.revision()!=rev)return;
        if(doc.filePath()!=path || text::sha256(text::readBounded(files.first(),text::archiveLimit))!=record.fileHash)
            throw std::runtime_error("工程或归档已更改，请重新选择");
        acceptPreview(parent,doc,std::move(draft));
        dialog.accept();
    });
    reload();dialog.resize(980,520);dialog.exec();
    stopScan();
}

void compareProject(QWidget *parent,const text::ProjectDocument &doc,QString file){
    const auto rev=doc.revision();
    const auto base=doc.bytes();
    if(file.isEmpty())file=QFileDialog::getOpenFileName(parent,"与当前有效工程比较",{},"PFL (*.pf *.pfl)");
    if(file.isEmpty() || rev!=doc.revision())return;
    try{
        auto alt=text::readBounded(file,text::maxBytes);
        QTemporaryDir dir;
        if(!dir.isValid())throw std::runtime_error("无法创建临时目录");
        auto a=dir.filePath("baseline.pfl"),b=dir.filePath("alternative.pfl"),out=dir.filePath("compare.json");
        for(auto pair:{qMakePair(a,base),qMakePair(b,alt)})
            if(!text::ProjectDocument::writeNewFile(pair.first,pair.second).empty())throw std::runtime_error("无法创建比较快照");
        QProcess process;
        auto program=QCoreApplication::applicationDirPath()+"/planforge-cli";
#ifdef Q_OS_WIN
        program+=".exe";
#endif
        process.setStandardOutputFile(out);
        process.setStandardErrorFile(QProcess::nullDevice());
        QDialog wait(parent);
        wait.setWindowTitle("正在比较两个输入快照…");
        auto cancel=new QPushButton("取消");
        (new QVBoxLayout(&wait))->addWidget(cancel);
        QObject::connect(cancel,&QPushButton::clicked,&wait,&QDialog::reject);
        wait.setWindowModality(Qt::WindowModal);
        QObject::connect(&process,&QProcess::finished,&wait,&QDialog::accept);
        QObject::connect(&process,&QProcess::errorOccurred,&wait,&QDialog::accept);
        QTimer timeout;
        timeout.setSingleShot(true);
        QObject::connect(&timeout,&QTimer::timeout,&wait,&QDialog::reject);
        if(int minutes=SolverProcess::runtimeMinutes())timeout.start(minutes*60000);
        process.start(program,{"compare",a,b,"--json"});
        if(process.state()!=QProcess::NotRunning && wait.exec()!=QDialog::Accepted){
            process.kill();process.waitForFinished();
            if(!timeout.isActive() && timeout.interval())throw std::runtime_error("比较超时");
            return;
        }
        if(process.state()!=QProcess::NotRunning || process.exitStatus()!=QProcess::NormalExit ||
           process.error()==QProcess::FailedToStart)throw std::runtime_error("同包 CLI 启动或运行失败");
        if(doc.revision()!=rev || base!=doc.bytes() || alt!=text::readBounded(file,text::maxBytes) ||
           base!=text::readBounded(a,text::maxBytes,true) || alt!=text::readBounded(b,text::maxBytes,true))
            throw std::runtime_error("输入已改变，请重新比较");
        auto raw=text::readBounded(out,text::reportLimit,true);
        auto data=QJsonDocument::fromJson(raw).object();
        auto left=data["baseline"].toObject(),right=data["alternative"].toObject();
        if(process.exitCode()!=0 || data["status"]!="compared" || data["result_schema_version"]!=1 ||
           !left["objectives"].isObject() || !right["objectives"].isObject()){
            QMessageBox::warning(parent,"比较失败","CLI 错误或不兼容的结果\n"+QString::fromUtf8(raw.left(2000)));return;
        }
        QDialog dialog(parent);
        dialog.setWindowTitle("只读方案比较 · 当前 → "+file);
        auto layout=new QVBoxLayout(&dialog);

        auto label=new QLabel("PFL v1 按编号匹配，无法确认删除重建。两侧保留各自配置，请核对策略、搜索预算及部分可排状态。\n"
            "当前 SHA-256  "+text::sha256(base)+"\n外部 SHA-256  "+text::sha256(alt));
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(label);
        auto pages=new QTabWidget;
        layout->addWidget(pages);
        auto table=new QTableWidget(0,3);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setHorizontalHeaderLabels({"指标","当前","外部"});
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        pages->addTab(table,"计算结果");
        auto row=[&](QString k,QJsonValue l,QJsonValue r){
            int i=table->rowCount();table->insertRow(i);
            int j=0;
            for(auto value:{QJsonValue(k),l,r})table->setItem(i,j++,new QTableWidgetItem(
                value.isNull() || value.isUndefined()?"不可用":value.toVariant().toString()));
        };
        row("状态",left["status"],right["status"]);
        for(auto group:{"objectives","search"}){
            auto x=left[group].toObject(),y=right[group].toObject();
            for(auto k:x.keys())if(!x[k].isArray() && !x[k].isObject())row(k,x[k],y[k]);
        }
        auto page=[&](QString title,QString body){
            auto view=new QPlainTextEdit(body);view->setReadOnly(true);pages->addTab(view,title);
        };
        page("限制与任务变化",QString::fromUtf8(QJsonDocument(QJsonObject{
            {"limits",data["comparison_limits"]},{"warning",data["warning"]},{"objective_limits",data["objective_limits"]},
            {"added",data["added"]},{"removed",data["removed"]},{"changes",data["task_changes"]}}).toJson()));
        page("输入差异",sourceDiff(base,alt));
        page("资源与完整 CLI JSON",QString::fromUtf8(raw));
        dialog.resize(950,650);dialog.exec();
    }catch(const std::exception &e){QMessageBox::warning(parent,"比较失败",QString::fromUtf8(e.what()));}
}
}
#include "pfl_history.moc"
