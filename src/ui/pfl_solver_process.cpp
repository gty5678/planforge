#include "pfl_solver_process.h"
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <utility>
#include <QSettings>
#include <stdexcept>

namespace pf::ui {
namespace {
void create(QString path,const QByteArray &bytes){
    QFile file(path);
    if(!file.open(QIODevice::NewOnly|QIODevice::WriteOnly) || file.write(bytes)!=bytes.size() || !file.flush())
        throw std::runtime_error(file.errorString().toStdString());
}
QByteArray read(QString path,qint64 limit){
    QFile file(path);
    if(!QFileInfo(path).isFile() || QFileInfo(path).isSymLink() ||
       !file.open(QIODevice::ReadOnly) || file.size()>limit)
        throw std::runtime_error("快照、结果或展示文件缺失、不可读或超限");
    auto bytes=file.read(std::min(limit,file.size())+1);
    if(file.error()!=QFile::NoError || bytes.size()>limit)throw std::runtime_error("文件读取失败或超限");
    return bytes;
}
}
int SolverProcess::runtimeMinutes(){
    bool ok=false;
    int value=QSettings().value("solver/runtimeMinutes",60).toInt(&ok);
    return ok && value>=0 && value<=35791?value:60;
}
SolverProcess::SolverProcess(QString program,int watchdogMs,qint64 maxOutput)
    :executable(program),timeout(watchdogMs),limit(maxOutput){
    if(executable.isEmpty()){
        executable=QCoreApplication::applicationDirPath()+"/planforge-cli";
#ifdef Q_OS_WIN
        executable+=".exe";
#endif
    }
    timer.setSingleShot(true);
    timer.setTimerType(Qt::PreciseTimer);
    connect(&timer,&QTimer::timeout,this,[this]{abort(phase==State::Starting?"CLI 启动超时":"外部进程运行超时");});
    connect(&child,&QProcess::started,this,[this]{
        if(phase==State::Cancelling)child.kill();
        else{
            timer.stop();
            const int ms=timeout<0?runtimeMinutes()*60000:timeout;
            if(ms>0)timer.start(ms);
            phase=State::Running;
            if(active && !active->request.existing && solveStarted)solveStarted();
        }
    });
    connect(&child,&QProcess::readyReadStandardOutput,this,&SolverProcess::drain);
    connect(&child,&QProcess::readyReadStandardError,this,&SolverProcess::drain);
    connect(&child,&QProcess::errorOccurred,this,[this](QProcess::ProcessError code){
        if(code==QProcess::FailedToStart){
            if(error.isEmpty())error="无法启动同包 planforge-cli，请检查安装、权限和依赖 "+child.errorString();
            finish();
        }else if(code!=QProcess::Crashed)abort(child.errorString());
    });
    connect(&child,&QProcess::finished,this,&SolverProcess::finish);
}
SolverProcess::~SolverProcess(){
    child.disconnect(this);
    cancel();
}
void SolverProcess::cancel(State reason){
    pending.reset();
    if(!active)return;
    discard=reason;
    phase=State::Cancelling;
    timer.stop();
    if(child.state()==QProcess::Running)child.kill();
}
void SolverProcess::submit(Request request,Callback done){
    cancel(State::Stale);
    request.id=++sequence;
    pending.emplace(Job{std::move(request),std::move(done)});
    if(!active)launch();
}
void SolverProcess::launch(){
    if(!pending || active)return;
    active=std::exchange(pending,std::nullopt);
    auto &r=active->request;
    phase=State::Starting;
    discard=State::Idle;
    output.clear();errors.clear();error.clear();
    try{
        r.hash=text::sha256(r.bytes);
        r.digest=text::fingerprint(r.input);
        directory=std::make_unique<QTemporaryDir>();
        if(!directory->isValid())throw std::runtime_error("无法创建排程临时目录");
        snapshot=directory->filePath("input.pfl");
        resultPath=directory->filePath("result.json");
        viewPath=directory->filePath("view.json");
        create(snapshot,r.bytes);
        snapshot=QFileInfo(snapshot).canonicalFilePath();
        if(snapshot.isEmpty())throw std::runtime_error("无法定位排程快照");
        if(r.existing)create(resultPath,text::resultFile(*r.existing,snapshot));
        if(!QFileInfo(executable).isAbsolute() || !QFileInfo(executable).isExecutable())
            throw std::runtime_error("请恢复同包 planforge-cli 并检查执行权限");
        child.setProgram(executable);
        child.setArguments({r.existing?"present":"solve",snapshot,"--json","--result",resultPath,"--view",viewPath});
        timer.start(15000);
        child.start(QIODevice::ReadOnly);
    }catch(const std::exception &e){
        error=QString::fromUtf8(e.what());
        finish();
    }
}
void SolverProcess::abort(QString message){
    if(!active || phase==State::Cancelling)return;
    error=message;
    phase=State::Cancelling;
    if(child.state()==QProcess::Running)child.kill();
}
void SolverProcess::drain(){
    auto out=child.readAllStandardOutput(),err=child.readAllStandardError();
    if(output.size()+out.size()>limit || errors.size()+err.size()>(1<<20)){
        abort("CLI 输出超过限制");
        return;
    }
    output+=out;
    errors+=err;
}
void SolverProcess::finish(){
    if(!active)return;
    timer.stop();
    if(child.isOpen())drain();
    auto job=std::move(*active);
    active.reset();
    const auto &r=job.request;
    ScheduleResult result;
    text::Presentation view;
    int code=child.exitCode();
    if(discard!=State::Idle)phase=discard;
    else{
        if(error.isEmpty()){
            try{
                if(child.exitStatus()!=QProcess::NormalExit)throw std::runtime_error("CLI 异常退出");
                if(code!=0 && code!=10){
                    auto doc=QJsonDocument::fromJson(output);
                    auto report=doc.object();
                    auto status=report["status"].toString();
                    auto issues=report["diagnostics"].toArray();
                    if(issues.isEmpty())issues=report["violations"].toArray();
                    error=status.isEmpty()?"CLI 未返回有效诊断":status+" "+report["termination_reason"].toString();
                    if(!issues.isEmpty())error+=" "+QString::fromUtf8(QJsonDocument(issues).toJson(QJsonDocument::Compact).left(2048));
                    error.replace(snapshot,r.project);
                }else{
                    auto bytes=read(resultPath,limit);
                    result=text::readResult(bytes,r.input,snapshot);
                    if((!r.existing && result.producerBuild!=text::capabilities()["engine_build"].toString()) ||
                       (result.isComplete()?0:10)!=code || result.inputDigest!=r.digest ||
                       text::sha256(read(snapshot,text::maxBytes))!=r.hash ||
                       (r.existing && bytes!=text::resultFile(*r.existing,snapshot)))
                        throw std::runtime_error("退出状态、结果或快照不匹配");
                    view=text::verifyPresentation(r.input,result,r.hash,bytes,output,read(viewPath,limit));
                }
            }catch(const std::exception &e){error=QString::fromUtf8(e.what());}
        }
        phase=!error.isEmpty()?State::Failed:code==0?State::Succeeded:State::Partial;
    }
    directory.reset();
    if(pending)QTimer::singleShot(0,this,&SolverProcess::launch);
    if(discard!=State::Idle)return;
    if(!error.isEmpty())error=QString("请求 #%1 · CLI %2 · ").arg(r.id).arg(code)+error+" "+QString::fromUtf8(errors.left(512));
    job.done(r,result,view,error);
}
}
