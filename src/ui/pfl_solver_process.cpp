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
    // Reap the child before releasing its snapshot, including a pending start.
    if(child.state()==QProcess::Starting)child.waitForStarted(1000);
    if(child.state()!=QProcess::NotRunning){
        child.kill();
        child.waitForFinished(2000);
    }
    if(worker)worker->wait();
}
void SolverProcess::cancel(State reason){
    pending.reset();
    if(!active)return;
    if(worker)worker->requestInterruption();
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
    snapshot.clear();expectedResult.clear();
    output.clear();errors.clear();error.clear();line.clear();stderrBytes=0;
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
        if(!r.existing && r.importPath.isEmpty()){
            startChild();
            return;
        }
        phase=State::Validating;
        struct Replay {ScheduleResult result; QByteArray bytes; QString failure;};
        auto replay=std::make_shared<Replay>();
        worker.reset(QThread::create([r,snapshot=snapshot,replay]{
            try{
                if(QThread::currentThread()->isInterruptionRequested())return;
                replay->result=r.existing?*r.existing:
                    text::readResult(text::readBounded(r.importPath,text::resultLimit),r.input,r.project);
                if(QThread::currentThread()->isInterruptionRequested())return;
                replay->bytes=text::resultFile(replay->result,snapshot);
            }catch(const std::exception &e){replay->failure=QString::fromUtf8(e.what());}
            catch(...){replay->failure="导入校验异常";}
        }));
        connect(worker.get(),&QThread::finished,this,[this,replay,id=r.id]{
            worker->wait();
            worker.reset();
            if(!active || active->request.id!=id)return;
            if(discard!=State::Idle || !replay->failure.isEmpty()){
                error=replay->failure;
                complete({},-1);
                return;
            }
            active->request.existing=std::move(replay->result);
            expectedResult=std::move(replay->bytes);
            startChild();
        },Qt::QueuedConnection);
        worker->start();
    }catch(const std::exception &e){
        error=QString::fromUtf8(e.what());
        complete({},-1);
    }
}
void SolverProcess::startChild(){
    const auto &r=active->request;
    phase=State::Starting;
    try{
        if(r.existing)create(resultPath,expectedResult);
        if(!QFileInfo(executable).isAbsolute() || !QFileInfo(executable).isExecutable())
            throw std::runtime_error("请恢复同包 planforge-cli 并检查执行权限");
        child.setProgram(executable);
        child.setArguments({r.existing?"present":"solve",snapshot,"--progress","--json","--result",resultPath,"--view",viewPath});
        timer.start(15000);
        child.start(QIODevice::ReadOnly);
    }catch(const std::exception &e){
        error=QString::fromUtf8(e.what());
        complete({},-1);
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
    if(!active || phase==State::Cancelling)return;
    if(output.size()+out.size()>limit || stderrBytes+err.size()>(1<<20)){
        abort("CLI 输出超过限制");
        return;
    }
    output+=out;
    stderrBytes+=err.size();
    static const QMap<QString,QString> labels{{"parse","读取与校验"},{"present","读取历史结果"},
        {"solve","构建约束"},{"candidate","搜索候选"},{"verified","候选已校验"},{"report","生成分析"},{"output","写入结果"}};
    for(char ch:err){
        if(ch!='\n'){
            if(line.size()<4096)line+=ch;
            continue;
        }
        auto record=std::exchange(line,QByteArray());
        if(!record.startsWith("PF_PROGRESS ")){
            if(errors.size()<512)errors+=record.left(512-errors.size())+'\n';
            continue;
        }
        if(record.size()>=4096 || !progress)continue;
        auto event=QJsonDocument::fromJson(record.mid(12)).object();
        auto label=labels.value(event["stage"].toString());
        if(event["v"]!=1 || label.isEmpty())continue;
        int count=event["candidates"].toInt(-1),verified=event["verified"].toInt(-1);
        if(count>=verified && verified>=0)label+=QString(" · 候选 %1 / 已验证 %2").arg(count).arg(verified);
        progress(label);
    }
}
void SolverProcess::finish(){
    if(!active || worker)return;
    timer.stop();
    if(child.isOpen())drain();
    if(!line.startsWith("PF_PROGRESS "))errors+=line.left(512);
    int code=child.exitCode();
    if(discard!=State::Idle || !error.isEmpty()){
        complete({},code);
        return;
    }
    phase=State::Validating;
    auto checked=std::make_shared<Validation>();
    const auto id=active->request.id;
    worker.reset(QThread::create([checked,r=active->request,snapshot=snapshot,resultPath=resultPath,
                                  viewPath=viewPath,limit=limit,output=std::move(output),expected=std::move(expectedResult),
                                  normal=child.exitStatus()==QProcess::NormalExit,code]{
        try{
            if(!normal)throw std::runtime_error("CLI 异常退出");
            if(code!=0 && code!=10){
                auto report=QJsonDocument::fromJson(output).object();
                auto status=report["status"].toString();
                auto issues=report["diagnostics"].toArray();
                if(issues.isEmpty())issues=report["violations"].toArray();
                checked->failure=status.isEmpty()?"CLI 未返回有效诊断":status+" "+report["termination_reason"].toString();
                if(!issues.isEmpty())checked->failure+=" "+QString::fromUtf8(QJsonDocument(issues).toJson(QJsonDocument::Compact).left(2048));
                return;
            }
            if(QThread::currentThread()->isInterruptionRequested())return;
            auto bytes=text::readBounded(resultPath,std::min(limit,text::resultLimit),true);
            auto &result=checked->result;
            result=text::readResult(bytes,r.input,snapshot);
            if((!r.existing && result.producerBuild!=text::capabilities()["engine_build"].toString()) ||
               (result.isComplete()?0:10)!=code || result.inputDigest!=r.digest ||
               text::sha256(text::readBounded(snapshot,text::maxBytes,true))!=r.hash ||
               (r.existing && bytes!=expected))
                throw std::runtime_error("退出状态、结果或快照不匹配");
            if(QThread::currentThread()->isInterruptionRequested())return;
            checked->view=text::verifyPresentation(r.input,result,r.hash,bytes,output,
                text::readBounded(viewPath,std::min(limit,text::viewLimit),true));
        }catch(const std::exception &e){checked->failure=QString::fromUtf8(e.what());}
        catch(...){checked->failure="结果校验异常";}
    }));
    connect(worker.get(),&QThread::finished,this,[this,checked,id,code]{
        worker->wait();
        worker.reset();
        if(active && active->request.id==id)complete(*checked,code);
    },Qt::QueuedConnection);
    worker->start();
}
void SolverProcess::complete(const Validation &checked,int code){
    auto job=std::move(*active);
    active.reset();
    const auto &r=job.request;
    if(error.isEmpty())error=checked.failure;
    phase=discard!=State::Idle?discard:!error.isEmpty()?State::Failed:code==0?State::Succeeded:State::Partial;
    expectedResult.clear();
    directory.reset();
    if(pending)QTimer::singleShot(0,this,&SolverProcess::launch);
    if(discard!=State::Idle)return;
    if(!error.isEmpty())error=QString("请求 #%1 · CLI %2 · ").arg(r.id).arg(code)+error+" "+QString::fromUtf8(errors.left(512));
    if(!snapshot.isEmpty())error.replace(snapshot,r.project);
    job.done(r,checked.result,checked.view,error.left(4096));
}
}
