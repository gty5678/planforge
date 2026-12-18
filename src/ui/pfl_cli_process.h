#pragma once
#include "planforge/text/pfl.h"
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
#include <functional>

namespace pf::ui {
struct CliOptions {
    QString program;
    int timeoutMs=-1;
    qint64 maxOutput=text::reportLimit;
};
struct CliReply {
    int code=-1;
    QByteArray output,diagnostic;
    QString error;
    bool cancelled=false;
};
QString writeSnapshot(const QTemporaryDir &dir,QString name,const QByteArray &bytes);

class CliProcess final:public QObject {
public:
    explicit CliProcess(CliOptions options);
    ~CliProcess() override;
    static int runtimeMinutes();
    const CliOptions &options() const {return config;}
    qint64 pid() const {return child?child->processId():0;}
    void start(QStringList args);
    void cancel();
    std::function<void()> started;
    std::function<void(QByteArray)> stderrChunk;
    std::function<void(CliReply)> completed;
private:
    CliOptions config;
    CliReply reply;
    QProcess *child=nullptr;
    void attach(QProcess *process);
    friend class CliProcessTest;
    QTimer timer;
    bool active=false;
    qint64 stderrBytes=0;
    void stop(QString error);
    void drain();
    void finish();
};
}
