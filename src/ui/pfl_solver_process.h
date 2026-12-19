#pragma once
#include "planforge/text/protocol.h"
#include <memory>
#include <functional>
#include "pfl_cli_process.h"
#include <QThread>

namespace pf::ui {
class SolverProcess : public QObject {
public:
    enum class State { Idle, Starting, Running, Validating, Cancelling, Cancelled, Stale, Failed, Succeeded, Partial };
    struct Request {
        QString project;
        quint64 generation,revision;
        QByteArray bytes;
        text::Input input;
        std::optional<ScheduleResult> existing;
        QString importPath={};
        quint64 id=0;
        QString hash={};
        QByteArray digest={};
    };
    using Callback=std::function<void(const Request &,const ScheduleResult &,const text::Presentation &,QString)>;
    explicit SolverProcess(QString program={},int watchdogMs=-1,qint64 maxOutput=text::reportLimit);
    static int runtimeMinutes(){return CliProcess::runtimeMinutes();}
    const CliOptions &options() const {return cli.options();}
    ~SolverProcess() override;
    void submit(Request request,Callback done);
    void cancel(State reason=State::Cancelled);
    std::function<void()> solveStarted;
    std::function<void(QString)> progress;
    State state() const {return phase;}
    QString temporaryPath() const {return directory?directory->path():QString();}
    QString programPath() const {return options().program;}
    qint64 pid() const {return cli.pid();}
private:
    struct Job {Request request; Callback done;};
    bool probingMethods=false;
    State phase=State::Idle,discard=State::Idle;
    quint64 sequence=0;
    std::optional<Job> pending,active;
    std::unique_ptr<QTemporaryDir> directory;
    QString snapshot,resultPath,viewPath,error;
    QByteArray errors,line,expectedResult;
    CliProcess cli; // destroyed before directory
    void launch();
    void startChild();
    void progressBytes(QByteArray err);
    struct Validation {
        ScheduleResult result;
        text::Presentation view;
        QString failure;
    };
    std::unique_ptr<QThread> worker;
    void finish(CliReply reply);
    void complete(const Validation &checked,int code);
};
}
