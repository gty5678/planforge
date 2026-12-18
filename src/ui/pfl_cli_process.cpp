#include "pfl_cli_process.h"
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <stdexcept>

namespace pf::ui {
QString writeSnapshot(const QTemporaryDir &dir,QString name,const QByteArray &bytes){
    if(!dir.isValid())throw std::runtime_error("无法创建 CLI 临时目录");
    QFile file(dir.filePath(name));
    if(!file.open(QIODevice::NewOnly|QIODevice::WriteOnly) || file.write(bytes)!=bytes.size() || !file.flush())
        throw std::runtime_error(file.errorString().toStdString());
    auto path=QFileInfo(file).canonicalFilePath();
    if(path.isEmpty())throw std::runtime_error("无法定位 CLI 快照");
    return path;
}
int CliProcess::runtimeMinutes(){
    bool ok=false;
    int value=QSettings().value("solver/runtimeMinutes",60).toInt(&ok);
    return ok && value>=0 && value<=35791?value:60;
}
CliProcess::CliProcess(CliOptions options):config(std::move(options)){
    if(config.program.isEmpty()){
        config.program=QCoreApplication::applicationDirPath()+"/planforge-cli";
#ifdef Q_OS_WIN
        config.program+=".exe";
#endif
    }
    timer.setSingleShot(true);
    timer.setTimerType(Qt::PreciseTimer);
    connect(&timer,&QTimer::timeout,this,[this]{
        stop(child->state()==QProcess::Starting?"CLI 启动超时":"外部进程运行超时");
    });
}
void CliProcess::attach(QProcess *process){
    child=process;
    connect(child,&QProcess::started,this,[this]{
        if(reply.cancelled || !reply.error.isEmpty()){child->kill();return;}
        timer.stop();
        int ms=config.timeoutMs<0?runtimeMinutes()*60000:config.timeoutMs;
        if(ms>0)timer.start(ms);
        if(started)started();
    });
    connect(child,&QProcess::readyReadStandardOutput,this,&CliProcess::drain);
    connect(child,&QProcess::readyReadStandardError,this,&CliProcess::drain);
    connect(child,&QProcess::errorOccurred,this,[this](QProcess::ProcessError code){
        if(code==QProcess::FailedToStart){
            if(reply.error.isEmpty())reply.error="无法启动同包 planforge-cli "+child->errorString();
            finish();
        }else if(code!=QProcess::Crashed)stop(child->errorString());
    });
    connect(child,&QProcess::finished,this,&CliProcess::finish);
}
CliProcess::~CliProcess(){
    if(!child)return;
    child->disconnect(this);
    if(child->state()==QProcess::Starting)child->waitForStarted(1000);
    if(child->state()!=QProcess::NotRunning){child->kill();child->waitForFinished(2000);}
}
void CliProcess::start(QStringList args){
    Q_ASSERT(!active);
    if(!child)attach(new QProcess(this));
    active=true;reply={};stderrBytes=0;
    QFileInfo exe(config.program);
    if(!exe.isAbsolute() || !exe.isFile() || !exe.isExecutable()){
        reply.error="请恢复同包 planforge-cli 并检查执行权限";
        finish();return;
    }
    timer.start(15000);
    child->start(config.program,args,QIODevice::ReadOnly);
}
void CliProcess::stop(QString error){
    if(!active)return;
    if(reply.error.isEmpty())reply.error=error;
    timer.stop();
    if(child->state()==QProcess::Starting){
        // Retire only this launch. A late signal must never touch the next request.
        auto *old=child;
        old->disconnect(this);
        child=nullptr;
        connect(old,&QProcess::started,old,&QProcess::kill);
        connect(old,&QProcess::finished,old,&QObject::deleteLater);
        connect(old,&QProcess::errorOccurred,old,[old](QProcess::ProcessError error){
            if(error==QProcess::FailedToStart)old->deleteLater();
        });
        active=false;
        if(completed)completed(std::move(reply));
        return;
    }
    if(child->state()==QProcess::Running)child->kill();
}
void CliProcess::cancel(){
    if(!active)return;
    reply.cancelled=true;
    stop({});
}
void CliProcess::drain(){
    auto out=child->readAllStandardOutput(),err=child->readAllStandardError();
    if(!active || reply.cancelled || !reply.error.isEmpty())return;
    if(reply.output.size()+out.size()>config.maxOutput || stderrBytes+err.size()>(1<<20)){
        stop("CLI 输出超过限制");return;
    }
    reply.output+=out;
    stderrBytes+=err.size();
    reply.diagnostic+=err.left(512-reply.diagnostic.size());
    if(stderrChunk && !err.isEmpty())stderrChunk(err);
}
void CliProcess::finish(){
    if(!active)return;
    timer.stop();
    if(child->isOpen())drain();
    active=false;
    if(!reply.cancelled && reply.error.isEmpty()){
        if(child->exitStatus()!=QProcess::NormalExit)reply.error="CLI 异常退出";
        else reply.code=child->exitCode();
    }
    if(completed)completed(std::move(reply));
}
}
