#pragma once
#include "planforge/scheduler.h"
#include <QJsonObject>

namespace pf::text {
constexpr int maxBytes=16*1024*1024;
struct Location {
    QString file,section,entity;
    int line=1,column=1,length=0;
};
struct Diagnostic {
    Location at;
    QString code,message;
    QString severity="error";
    QJsonObject json() const;
};
struct Field {
    Location at;
    QString value;
    bool quoted=false;
};
struct Record {
    Location at;
    QMap<QString,Field> fields;
};
using Document=QVector<Record>;
struct Input {
    ScheduleModel model;
    ScheduleOptions options;
    QString name,sourceDb;
    int sourceRun=0;
    QMap<int,Location> locations;
};
struct ParseResult {
    std::optional<Input> input;
    QVector<Diagnostic> diagnostics;
};
ParseResult parse(QByteArray bytes,QString file={}, Document *syntax=nullptr);
void convert(const Document &records,ParseResult &result,Location root);
QString activityId(const Activity &task);
QString resourceId(const Resource &resource);
QString timestamp(QDateTime time);
QString executionName(ExecutionStatus status);
QByteArray encode(const Input &input);
QJsonObject report(const Input &input,const ScheduleResult &result,int task=0);
QJsonObject compare(const Input &a,const Input &b);
int exitCode(ScheduleStatus status);
}
