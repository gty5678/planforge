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
    QFile input(args.at(1));
    if(!input.open(QIODevice::ReadOnly))return 3;
    auto raw=input.readAll();
    if(raw.contains("events")){
        fputs("noise\nPF_PROGRESS {\"v\":1,",stderr);
        fflush(stderr);
        QThread::msleep(20);
        fputs("\"stage\":\"parse\"}\nPF_PROGRESS {bad}\nPF_PROGRESS {\"v\":2,\"stage\":\"output\"}\n",stderr);
        fputs(("PF_PROGRESS "+QByteArray(5000,'x')+"\n").constData(),stderr);
    }
    if(raw.contains("stall"))QThread::sleep(30);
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
