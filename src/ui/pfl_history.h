#pragma once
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
inline void archiveResult(QString file,const QByteArray &bytes,const ScheduleResult &result,QString path){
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
struct Archive {
    QString source;
    text::Input input;
    ScheduleResult result;
    QByteArray raw;
};
inline Archive readArchive(QString file){
    auto archive=QJsonDocument::fromJson(text::readBounded(file,text::archiveLimit)).object();
    auto bytes=text::decodeBounded(archive["pfl_base64"].toString(),text::maxBytes);
    auto envelope=archive["result"].toObject();
    auto source=envelope["source"].toString();
    auto parsed=text::parse(bytes,source);
    if(!parsed.input || source.isEmpty())throw std::invalid_argument("归档缺少有效工程快照");
    auto result=text::readResult(QJsonDocument(envelope).toJson(),*parsed.input,source);
    return {source,*parsed.input,result,bytes};
}
inline void viewArchive(QWidget *parent,QString file){
    auto [source,snapshot,result,raw]=readArchive(file);
    QDialog dialog(parent);
    dialog.setWindowTitle("只读历史 · "+snapshot.name);
    auto *layout=new QVBoxLayout(&dialog);
    auto *info=new QLabel(source+(result.isComplete()?" · 完整方案":" · 部分方案"));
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
    tabs->setEnabled(false);
    presenter.submit({source,0,0,raw,snapshot,result},
        [&](const auto &,const ScheduleResult &validated,const text::Presentation &view,QString error){
            if(!error.isEmpty()){info->setText(error);return;}
            auto prepared=prepareCharts(snapshot,validated,view.chain);
            gantt->setPreparedData(prepared);
            dual->setPreparedData(prepared);
            single->setPreparedData(prepared);
            populateAnalysis(analysis,view.report,validated);
            tabs->setEnabled(true);
        });
    tabs->addTab(analysis,"只读分析");
    dialog.resize(1150,730);
    dialog.exec();
}

inline QStringList archiveSummary(const ScheduleResult &r){
    const auto &v=r.objectives;
    auto finish=r.isComplete()?v.finish:v.subsetFinish;
    return {r.isComplete()?"完整":"部分",finish.isValid()?text::timestamp(finish):"不适用",
        v.lateDays?QString::number(*v.lateDays):"不适用",QString::number(r.pendingTaskIds.size()),
        v.crewChanges?QString::number(*v.crewChanges):"不适用"};
}
inline void compareArchives(QWidget *parent,const Archive &a,const Archive &b){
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
        if(!left.contains(id))new QTreeWidgetItem(tree,{key,y.name,"新增"});
        else if(!right.contains(id))new QTreeWidgetItem(tree,{key,x.name,"删除"});
        else if(x.name!=y.name || x.type!=y.type || x.parentId!=y.parentId)
            new QTreeWidgetItem(tree,{key,x.name+" → "+y.name,"可能改名或编号重用，未匹配"});
        else{
            auto before=span(a.result,id),after=span(b.result,id);
            if(before!=after)new QTreeWidgetItem(tree,{key,x.name,"变化",before,after});
        }
    }
    for(int i=0;i<5;++i)tree->resizeColumnToContents(i);
    dialog.resize(1080,550);dialog.exec();
}
inline void browseHistory(QWidget *parent,text::ProjectDocument &doc,QString path,const std::optional<ScheduleResult> &current){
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
    std::unique_ptr<QThread> scan;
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
        scan.reset(QThread::create([paths,tree,epoch=generation,&generation]{
            for(int i=0;i<paths.size();++i){
                if(QThread::currentThread()->isInterruptionRequested())break;
                QStringList summary;
                try{summary=archiveSummary(readArchive(paths[i]).result);}
                catch(const std::exception &e){summary<<"无效"<<QString::fromUtf8(e.what());}
                QMetaObject::invokeMethod(tree,[tree,i,summary,epoch,&generation]{
                    if(epoch!=generation)return;
                    auto *row=tree->topLevelItem(i);
                    for(int col=0;col<summary.size();++col)row->setText(2+col,summary[col]);
                    if(i+1==tree->topLevelItemCount())
                        for(int col=2;col<7;++col)tree->resizeColumnToContents(col);
                },Qt::QueuedConnection);
            }
        }));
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
    action("对比两次",2,[&](QStringList files){compareArchives(&dialog,readArchive(files.first()),readArchive(files.last()));});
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
        auto record=readArchive(files.first());
        auto draft=doc;
        auto rev=doc.revision();
        QStringList preview;
        auto errors=draft.importBaseline(record.source,record.input,record.result,preview);
        if(!errors.empty())throw std::runtime_error(errors.first().message.toStdString());
        QMessageBox prompt(QMessageBox::Question,"批准基准",preview.first()+"\n确认更新稳定性基准？",
                           QMessageBox::Yes|QMessageBox::Cancel,&dialog);
        prompt.setDefaultButton(QMessageBox::Cancel);
        prompt.setDetailedText(preview.join("\n"));
        if(prompt.exec()!=QMessageBox::Yes || doc.revision()!=rev)return;
        doc=std::move(draft);
        dialog.accept();
    });
    reload();dialog.resize(980,520);dialog.exec();
    stopScan();
}
}
