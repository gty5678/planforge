#pragma once
#include "planforge/text/protocol.h"
#include <memory>
#include <functional>
#include <QProcess>
#include <QTimer>
#include <QThread>
#include <QTemporaryDir>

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
        QString importPath;
        quint64 id=0;
        QString hash;
        QByteArray digest;
    };
    using Callback=std::function<void(const Request &,const ScheduleResult &,const text::Presentation &,QString)>;
    explicit SolverProcess(QString program={},int watchdogMs=-1,qint64 maxOutput=text::reportLimit);
    static int runtimeMinutes();
    ~SolverProcess() override;
    void submit(Request request,Callback done);
    void cancel(State reason=State::Cancelled);
    std::function<void()> solveStarted;
    std::function<void(QString)> progress;
    State state() const {return phase;}
    QString temporaryPath() const {return directory?directory->path():QString();}
    QString programPath() const {return child.program();}
    qint64 pid() const {return child.processId();}
private:
    struct Job {Request request; Callback done;};
    QString executable;
    int timeout;
    qint64 limit;
    State phase=State::Idle,discard=State::Idle;
    quint64 sequence=0;
    std::optional<Job> pending,active;
    std::unique_ptr<QTemporaryDir> directory;
    QString snapshot,resultPath,viewPath,error;
    QByteArray output,errors,line,expectedResult;
    qint64 stderrBytes=0;
    QProcess child;
    QTimer timer;
    void launch();
    void startChild();
    void drain();
    void abort(QString message);
    struct Validation {
        ScheduleResult result;
        text::Presentation view;
        QString failure;
    };
    std::unique_ptr<QThread> worker;
    void finish();
    void complete(const Validation &checked,int code);
};
}
