#include "pfl_dialog.h"
#include "cli/snapshot.h"
#include <QDir>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <exception>

namespace pf::ui {
namespace {
// Keep SQLite and parsing off the GUI thread. A modal window prevents project
// changes until the worker has closed all connections and finished publication.
class Progress final:public QDialog {
public:
    using QDialog::QDialog;
    void reject() override {}
};
template<class Operation>
void run(QWidget *parent,const QString &label,Operation operation){
    Progress dialog(parent);
    dialog.setWindowTitle("Planforge");
    dialog.setWindowFlag(Qt::WindowCloseButtonHint,false);
    dialog.setMinimumWidth(360);
    auto *layout=new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(label));
    auto *bar=new QProgressBar;
    bar->setRange(0,0);
    layout->addWidget(bar);
    std::exception_ptr error;
    QFutureWatcher<void> worker;
    QObject::connect(&worker,&QFutureWatcher<void>::finished,&dialog,&QDialog::accept);
    worker.setFuture(QtConcurrent::run([&]{
        try{operation();}
        catch(...){error=std::current_exception();}
    }));
    dialog.exec();
    worker.waitForFinished();
    if(error)std::rethrow_exception(error);
}
QString destination(QWidget *parent,QString title,QString initial,QString suffix,QString filter){
    QFileDialog dialog(parent,title,QFileInfo(initial).absolutePath(),filter);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(suffix);
    // A new project cannot replace an existing file. Avoid offering a misleading overwrite prompt.
    if(suffix=="planforge")dialog.setOption(QFileDialog::DontConfirmOverwrite);
    dialog.selectFile(QFileInfo(initial).fileName());
    if(dialog.exec()!=QDialog::Accepted)return {};
    auto path=dialog.selectedFiles().value(0);
    if(QFileInfo(path).suffix().compare(suffix,Qt::CaseInsensitive)!=0)
        throw std::runtime_error(("请使用 ."+suffix+" 扩展名").toStdString());
    return path;
}
bool confirm(QWidget *parent,const text::Input &input){
    const auto &model=input.model;
    int history=0,generated=0,events=0;
    for(const auto &a:model.tasks){
        if(a.previousDates || a.previousCrewId || a.previousProductiveIntervals)++history;
        if(a.type==ActivityType::Milestone)++events;
    }
    for(const auto &link:model.dependencies)if(link.sourceType!="manual")++generated;
    QString summary=QString("任务 %1 项，事件 %2 个，关系 %3 条，资源 %4 项，材料 %5 种。")
        .arg(model.tasks.size()-events).arg(events).arg(model.dependencies.size())
        .arg(model.availableResources?model.availableResources->size():0).arg(model.site.materials.size());
    summary+="\n现场记录来自所选文件。导入后请点击“重新排期”计算日期。";
    if(history)summary+=QString("\n%1 项历史偏好仅用于首次排程，不创建历史版本。").arg(history);
    if(generated)summary+=QString("\n%1 条生成关系将转为手工 FS 关系，原模板和路径拓扑不会恢复。").arg(generated);
    QMessageBox box(generated?QMessageBox::Warning:QMessageBox::Question,"导入 PFL",
                    "导入到独立新工程并打开？",QMessageBox::NoButton,parent);
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(summary);
    auto *create=box.addButton("选择新工程位置…",QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.exec();
    return box.clickedButton()==create;
}
}
bool isPflFile(const QString &path){
    auto suffix=QFileInfo(path).suffix().toLower();
    return suffix=="pfl" || suffix=="pf" || suffix=="txt";
}
QString choosePfl(QWidget *parent,const QString &directory){
    return QFileDialog::getOpenFileName(parent,"导入 PFL",directory,"PFL 工程描述 (*.pfl *.pf *.txt)");
}
QString importPfl(QWidget *parent,const QString &path){
    if(path.isEmpty())return {};
    text::ParseResult parsed;
    run(parent,"正在校验 PFL 文件…",[&]{parsed=snapshot::readFile(path);});
    if(!parsed.input){
        QStringList issues;
        for(const auto &d:parsed.diagnostics)
            issues<<QString("第 %1 行，第 %2 列  %3  [%4 %5]  %6")
                .arg(d.at.line).arg(d.at.column).arg(d.code,d.at.section,d.at.entity,d.message);
        QMessageBox box(QMessageBox::Warning,"PFL 校验失败",issues.first(),QMessageBox::Ok,parent);
        box.setTextFormat(Qt::PlainText);
        if(issues.size()>1)box.setDetailedText(issues.join('\n'));
        box.exec();
        return {};
    }
    if(!confirm(parent,*parsed.input))return {};
    const QFileInfo source(path);
    auto initial=source.absoluteDir().filePath(source.completeBaseName()+".planforge");
    if(QFileInfo::exists(initial))initial=source.absoluteDir().filePath(source.completeBaseName()+"-导入.planforge");
    auto target=destination(parent,"导入为新工程",initial,"planforge","Planforge 工程 (*.planforge)");
    if(target.isEmpty())return {};
    run(parent,"正在创建新工程并核对导入数据…",[&]{
        snapshot::importFile(std::move(*parsed.input),target,false,snapshot::ImportPolicy::IndependentProject);
    });
    return target;
}
QString exportPfl(QWidget *parent,const QString &project){
    const QFileInfo source(project);
    auto initial=source.absoluteDir().filePath(source.completeBaseName()+".pfl");
    auto path=destination(parent,"导出 PFL 求解快照",initial,"pfl","PFL 工程描述 (*.pfl)");
    if(path.isEmpty())return {};
    for(auto suffix:{"","-wal","-shm","-journal"})
        if(snapshot::sameFile(project+suffix,path))throw std::runtime_error("不能覆盖当前工程或其辅助文件");
    run(parent,"正在导出 PFL 求解快照…",[&]{
        auto bytes=snapshot::exportFile(project);
        QSaveFile output(path);
        if(!output.open(QIODevice::WriteOnly) || output.write(bytes)!=bytes.size() || !output.commit())
            throw std::runtime_error(output.errorString().toStdString());
    });
    return path;
}
}
