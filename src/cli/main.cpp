#include "planforge/text/protocol.h"
#include "snapshot.h"
#include "planforge/text/pfl.h"
#include <QCoreApplication>
#include <QFile>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QSaveFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <csignal>
#include <cstdio>
#ifdef Q_OS_WIN
#include <io.h>
#include <fcntl.h>
#endif

namespace {
using namespace pf;
using namespace pf::text;
std::atomic_bool cancelled=false;
static_assert(std::atomic_bool::is_always_lock_free);
void interrupt(int){cancelled.store(true);}
struct Failure {
    int code;
    QVector<Diagnostic> diagnostics;
};
[[noreturn]] void fail(int code,QString message,QString file={}){
    QString key=code==2?"PFL800":code==3?"PFL700":code==4?"PFL300":code==5?"PFL600":"PFL900";
    throw Failure{code,{{{file,{},{ }},key,message}}};
}
void print(const QByteArray &bytes,FILE *stream=stdout){
    if(fwrite(bytes.constData(),1,bytes.size(),stream)!=size_t(bytes.size()) || fflush(stream))fail(3,"输出失败");
}
void writeFile(QString path,QByteArray data){
    if(path.isEmpty()){print(data);return;}
    QSaveFile output(path);
    if(!output.open(QIODevice::WriteOnly) || output.write(data)!=data.size() || !output.commit())
        fail(3,output.errorString(),path);
}
Input load(QString path){
    auto result=snapshot::readFile(path);
    if(!result.input)throw Failure{result.diagnostics.first().code=="PFL700"?3:4,result.diagnostics};
    return std::move(*result.input);
}
QByteArray json(QJsonObject obj){return QJsonDocument(obj).toJson(QJsonDocument::Indented);}
void checkTarget(QString input,QString output){
    if(!output.isEmpty() && snapshot::sameFile(input,output))fail(3,"禁止覆盖输入",output);
}
int run(QStringList args,bool machine){
    args.removeFirst();
    if(args==QStringList{"schema","--json"}){print(json(languageSchema()));return 0;}
    if(args==QStringList{"--capabilities","--json"}){print(json(capabilities()));return 0;}
    if(machine && args.size()==2 && (args.contains("--help") || args.contains("--version")))args.removeOne("--json");
    if(args==QStringList{"--help"} || args==QStringList{"--version"}){
        QString message=args.first()=="--version"?"planforge-cli 0.1.0 (PFL v1)":
            "planforge-cli schema --json\nplanforge-cli --capabilities --json\nplanforge-cli present FILE --result FILE --view FILE --json [--progress]\nplanforge-cli validate|solve FILE [--json] [solve: --result FILE [--view FILE] [--progress]] [--output FILE]\n"
            "planforge-cli compare BASELINE ALTERNATIVE [--json] [--output FILE]\n"
            "planforge-cli format FILE [--output FILE] [--json]\n"
            "planforge-cli explain FILE --task T1|EV1 [--json] [--output FILE]";
        print(machine?json({{"message",message}}):message.toUtf8()+"\n");return 0;
    }
    if(args.size()<2)fail(2,"请提供命令和输入文件，参见 --help");
    auto command=args.takeFirst();auto path=args.takeFirst();
    if(path.startsWith("--"))fail(2,"缺少输入文件");
    QString task,output,alternative,resultPath,viewPath;
    if(command=="compare"){
        if(args.isEmpty() || args.first().startsWith("--"))fail(2,"缺少第二个方案");
        alternative=args.takeFirst();
    }
    bool jsonFlag=false,progress=false,identity=false,viewRefs=false;
    while(!args.isEmpty()){
        auto key=args.takeFirst();
        if(key=="--progress" && !progress && (command=="solve" || command=="present"))progress=true;
        else if(key=="--view-refs" && !viewRefs)viewRefs=true;
        else if(key=="--identity" && command=="compare" && !identity)identity=true;
        else if(key=="--json" && !jsonFlag)jsonFlag=true;
        else if(key=="--output" && output.isNull() && !args.isEmpty() && !args.first().startsWith("--"))output=args.takeFirst();
        else if((key=="--result" || key=="--view") && (command=="solve" || command=="present") &&
                !args.isEmpty() && !args.first().startsWith("--")){
            auto &target=key=="--result"?resultPath:viewPath;
            if(!target.isNull())fail(2,"重复路径");
            target=args.takeFirst();
            if(target.isEmpty())fail(2,"路径为空");
            checkTarget(path,target);
        }
        else if(key=="--task" && task.isNull() && !args.isEmpty() && !args.first().startsWith("--"))task=args.takeFirst();
        else fail(2,"未知、重复或缺值选项 "+key);
    }
    if((command=="explain")!=!task.isNull() || (!output.isNull() && output.isEmpty()) ||
        !QStringList{"validate","present","solve","explain","format","compare"}.contains(command))fail(2,"命令或选项不匹配");
    checkTarget(path,output);
    if(!resultPath.isEmpty())checkTarget(resultPath,output);
    if(viewRefs && viewPath.isEmpty())fail(2,"--view-refs 需要 --view");
    if(command=="present" && viewPath.isEmpty())fail(2,"present 需要 --view");
    if(!viewPath.isEmpty()){
        if(!jsonFlag || resultPath.isEmpty())fail(2,"--view 需要 --result 和 --json");
        checkTarget(resultPath,viewPath);
        checkTarget(viewPath,output);
    }
    if(command=="solve" || command=="present"){
        for(const auto &target:{viewPath,command=="solve"?resultPath:QString(),output}){
            if(target.isEmpty())continue;
            QFileInfo info(target);
            if(info.isSymLink() || info.exists())fail(3,"请使用新的输出文件",target);
        }
    }
    auto read=[](QString file,qint64 limit){
        try{return readBounded(file,limit);}
        catch(const std::invalid_argument &e){fail(4,QString::fromUtf8(e.what()),file);}
        catch(const std::exception &e){fail(3,QString::fromUtf8(e.what()),file);}
    };
    QElapsedTimer throttle;
    auto notify=[&](const char *stage,int candidates=-1,int verified=-1){
        if(!progress)return;
        QJsonObject event{{"v",1},{"stage",stage}};
        if(candidates>=0){
            if(candidates>1 && throttle.isValid() && throttle.elapsed()<250)return;
            throttle.start();
            event["candidates"]=candidates;
            event["verified"]=verified;
        }
        print("PF_PROGRESS "+QJsonDocument(event).toJson(QJsonDocument::Compact)+'\n',stderr);
    };
    notify("parse");
    auto raw=viewPath.isEmpty() && !identity?QByteArray():read(path,maxBytes);
    auto input=[&]{
        if(viewPath.isEmpty() && !identity)return load(path);
        auto parsed=parse(raw,path);
        if(!parsed.input)throw Failure{4,parsed.diagnostics};
        return std::move(*parsed.input);
    }();
    QJsonObject doc{{"result_schema_version",1},{"input_format_version",1},{"status","valid"},{"diagnostics",QJsonArray{}}};
    QByteArray encoded;
    auto reportBytes=[&]() -> const QByteArray &{
        if(encoded.isNull())encoded=json(doc);
        return encoded;
    };
    int code=0;
    if(command=="compare"){
        checkTarget(alternative,output);
        QByteArray second;
        auto other=[&]{
            if(!identity)return load(alternative);
            second=read(alternative,maxBytes);
            auto parsed=parse(second,alternative);
            if(!parsed.input)throw Failure{4,parsed.diagnostics};
            return std::move(*parsed.input);
        }();
        input.options.cancelRequested=other.options.cancelRequested=&cancelled;
        doc=compare(input,other);
        if(identity){
            doc["engine_build"]=capabilities()["engine_build"];
            doc["baseline_sha256"]=sha256(raw);
            doc["alternative_sha256"]=sha256(second);
        }
        if(cancelled.load())code=14;
    }else if(command=="format"){
        auto bytes=encode(input);
        if(!machine || !output.isEmpty())writeFile(output,bytes);
        if(machine){doc["pfl"]=QString::fromUtf8(bytes);print(json(doc));}
        return 0;
    }else if(command=="validate"){
        QJsonArray warnings;
        for(const auto &a:input.model.tasks){
            if(a.eventStatus==EventStatus::Pending)
                warnings.append(Diagnostic{input.locations[a.id],"PFL501","待发生事件可能阻断后续活动","warning"}.json());
            if(a.execution.status==ExecutionStatus::Suspended && !a.execution.resumeAt.isValid())
                warnings.append(Diagnostic{input.locations[a.id],"PFL502","暂停活动尚无预计复工时间","warning"}.json());
        }
        doc["diagnostics"]=warnings;
    }else{
        int selected=0;
        if(command=="explain"){
            for(auto &a:input.model.tasks)if(activityId(a)==task)selected=a.id;
            if(!selected)fail(4,"任务不存在 "+task,path);
        }
        input.options.cancelRequested=&cancelled;
        auto source=QFileInfo(path).canonicalFilePath();
        QByteArray bytes;
        notify(command=="present"?"present":"solve");
        if(progress && command=="solve")input.options.progress=notify;
        if(command=="present")bytes=read(resultPath,resultLimit);
        ScheduleResult result;
        if(command=="present"){
            auto archived=readResult(bytes,input,source);
            ScheduleResult checked=archived;
            // Recheck archived hard constraints without running a search. Old
            // archives stay untouched on disk; invalid ones are reported only.
            SchedulingEngine::validate(input.model,input.options,checked);
            if(!checked.violations.isEmpty())result=std::move(checked);
            else result=std::move(archived);
        }else result=solve(input);
        notify("report");
        CriticalPathResult chain;
        doc=report(input,result,selected,&chain,viewRefs);
        notify("output");
        code=exitCode(result.status);
        if(!resultPath.isEmpty() && result.publishable()){
            if(command=="solve"){
                bytes=resultFile(result,source);
                writeFile(resultPath,bytes);
            }
            if(!viewPath.isEmpty()){
                QJsonArray process,driving;
                for(auto [a,b]:chain.processLinks)process.append(QJsonArray{a,b});
                for(auto [a,b,kind]:chain.drivingLinks)driving.append(QJsonArray{a,b,kind});
                QJsonObject view{{"protocol",capabilities()},{"snapshot_sha256",sha256(raw)},
                    {"input_sha256",QString::fromLatin1(result.inputDigest.toHex())},
                    {"result_sha256",sha256(bytes)},{"report_sha256",sha256(reportBytes())},
                    {"process",process},{"driving",driving}};
                view["checksum"]=sha256(QJsonDocument(view).toJson(QJsonDocument::Compact));
                writeFile(viewPath,json(view));
            }
        }
    }
    writeFile(output,reportBytes());
    if(machine && !output.isEmpty())print(reportBytes());
    return code;
}
}
int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
#ifdef Q_OS_WIN
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    std::signal(SIGINT,interrupt);
    auto args=app.arguments();bool machine=args.contains("--json");
    Failure failure;
    try{return run(args,machine);}
    catch(const Failure &e){failure=e;}
    catch(const std::exception &e){
        bool invalid=dynamic_cast<const std::invalid_argument *>(&e);
        failure={invalid?4:5,{{{args.value(2),{},{}},invalid?"PFL500":"PFL900",QString::fromUtf8(e.what())}}};
    }
    QJsonArray errors;
    for(auto &d:failure.diagnostics)errors.append(d.json());
    try{
        print(json({{"result_schema_version",1},{"status","error"},{"diagnostics",errors}}),machine?stdout:stderr);
    }catch(const Failure &){return 3;}
    return failure.code;
}
