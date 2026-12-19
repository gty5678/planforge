#include <QFileInfo>
#include <cstdlib>
#include <QCoreApplication>
#include <QFile>
#include <QThread>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <cstdio>
#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif

// Select a fault using the task name in the private test fixture.
int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
#ifdef Q_OS_WIN
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    auto args=app.arguments().mid(1);
    if(args.first()=="--capabilities"){
        fputs(R"({"features":["solve","present","view","progress-v1"]})",stdout);
        return 0;
    }
    QFile input(args.at(1));
    if(!input.open(QIODevice::ReadOnly))return 3;
    auto raw=input.readAll();
    if(args.first()=="compare" && raw.contains("stderrFlood")){
        auto bytes=QByteArray(1100000,'x');
        fwrite(bytes.constData(),1,bytes.size(),stderr);fflush(stderr);
        QThread::sleep(10);return 0;
    }
    if(raw.contains("events")){
        fputs("noise\nPF_PROGRESS {\"v\":1,",stderr);
        fflush(stderr);
        QThread::msleep(20);
        fputs("\"stage\":\"parse\"}\nPF_PROGRESS {bad}\nPF_PROGRESS {\"v\":2,\"stage\":\"output\"}\n",stderr);
        fputs(("PF_PROGRESS "+QByteArray(5000,'x')+"\n").constData(),stderr);
    }
    if(raw.contains("stall"))QThread::sleep(30);
    if(args.first()!="compare" && raw.contains("# solveHold=")){
        auto marker=QString::fromUtf8(raw.mid(raw.indexOf("# solveHold=")+12)).trimmed();
        marker=marker.section('\n',0,0);
        QFile ready(marker);
        if(!ready.open(QIODevice::NewOnly|QIODevice::WriteOnly))return 6;
        ready.write("ready");ready.close();
        for(int i=0;i<1500 && !QFile::exists(marker+".go");++i)QThread::msleep(10);
    }
    if(raw.contains("crash")){
#ifdef Q_OS_WIN
        std::_Exit(0xC0000005);
#else
        std::abort();
#endif
    }
    if(raw.contains("flood")){puts(QByteArray(8192,'x').constData());return 0;}
    if(raw.contains("missing")){puts("{}");return 0;}
    QProcess cli;
    cli.start(CLI_PATH,args);
    if(!cli.waitForFinished(10000))return 5;
    auto out=cli.readAllStandardOutput();
    if(args.first()=="compare"){
        if(raw.contains("wrongBuild") || raw.contains("swapSides") || raw.contains("replayThird") || raw.contains("legacyScope") || raw.contains("badLimits") || raw.contains("badVersion") || raw.contains("badMetric") || raw.contains("badStatus")){
            auto object=QJsonDocument::fromJson(out).object();
            if(raw.contains("legacyScope"))for(auto key:{"baseline","alternative"}){
                auto side=object[key].toObject();
                auto summary=side["summary"].toObject();summary.remove("scope");
                side["summary"]=summary;object[key]=side;
            }
            if(raw.contains("wrongBuild"))object["engine_build"]="old";
            if(raw.contains("swapSides")){
                auto original=object.value("baseline_sha256");
                object["baseline_sha256"]=object.value("alternative_sha256");
                object["alternative_sha256"]=original;
            }
            if(raw.contains("replayThird"))object["alternative_sha256"]=QString(64,'0');
            if(raw.contains("badVersion"))object["result_schema_version"]=100;
            if(raw.contains("badLimits"))object["comparison_limits"]="invalid";
            if(raw.contains("badMetric"))object["finish_delta_ms"]="invalid";
            if(raw.contains("badStatus"))object["status"]="feasible";
            out=QJsonDocument(object).toJson();
        }
        if(raw.contains("snapshotEdit")){
            input.close();if(!input.open(QIODevice::Append))return 6;
            input.write("# corrupt");input.close();
        }
        if(raw.contains("# signal=")){
            auto path=QString::fromUtf8(raw.mid(raw.indexOf("# signal=")+9));
            QFile ready(path);
            if(!ready.open(QIODevice::NewOnly|QIODevice::WriteOnly))return 6;
            ready.write(QFileInfo(input).absolutePath().toUtf8());ready.close();
            for(int i=0;i<800 && !QFile::exists(path+".go");++i)QThread::msleep(10);
        }
    }
    if(raw.contains("garbage"))out.prepend("log");
    for(auto key:{"--result","--view"}){
        QString field;
        if(QString(key)=="--result"){
            for(auto name:{"source","engine","input_sha256","result_schema_version","schedule_v1"})
                if(raw.contains(name))field=name;
        }else if(raw.contains("protocol"))field="protocol";
        if(field.isEmpty())continue;
        QFile file(args.at(args.indexOf(key)+1));
        if(!file.open(QIODevice::ReadWrite))return 3;
        auto obj=QJsonDocument::fromJson(file.readAll()).object();
        obj[field]="wrong";
        file.resize(0);
        file.seek(0);
        file.write(QJsonDocument(obj).toJson());
    }
    if(raw.contains("holdExit")){
        auto half=out.size()/2;
        fwrite(out.constData(),1,half,stdout);
        fflush(stdout);
        out.remove(0,half);
        QFile ready(input.fileName()+".ready");
        if(!ready.open(QIODevice::NewOnly|QIODevice::WriteOnly))return 6;
        ready.close();
        for(int i=0;i<1000 && !QFile::exists(input.fileName()+".go");++i)QThread::msleep(10);
    }
    fwrite(out.constData(),1,out.size(),stdout);
    return raw.contains("mismatch")?10:cli.exitCode();
}
