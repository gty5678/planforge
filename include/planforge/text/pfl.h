#pragma once
#include "planforge/scheduler.h"
#include "planforge/paths.h"
#include "planforge/templates.h"
#include "planforge/project_settings.h"
#include <QJsonObject>

namespace pf::text {
constexpr qint64 resultLimit=96LL<<20,archiveLimit=120LL<<20,viewLimit=32LL<<20,reportLimit=128LL<<20;
QByteArray readBounded(const QString &path,qint64 limit,bool privateFile=false);
QJsonObject readEnvelope(const QByteArray &data);
QByteArray decodeBounded(const QString &encoded,qint64 limit);
constexpr int maxBytes=16*1024*1024;
struct Location {
    QString file,section,entity;
    int line=1,column=1,length=0;
    bool global=false; // UI hint only, keep the v1 diagnostic JSON unchanged.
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
struct Catalog {
    QMap<QString,TradeDefinition> trades;
    QMap<QDate,QString> holidays;
    QMap<QPair<int,QDate>,QString> exceptions;
    QMap<int,ProcessTemplate> processes;
    QMap<int,ProductionModel> standards;
    QMap<int,WorkTemplateStep> steps;
    QMap<int,Dependency> processLinks,stepLinks;
    QMap<int,PathNode> nodes;
    QMap<int,PathSegment> segments;
    QMap<int,RouteTemplate> routes;
    QMap<int,RouteStep> routeSteps;
};
struct Input {
    ScheduleModel model;
    ScheduleOptions options;
    QString name;
    QMap<int,Location> locations;
    Catalog catalog;
    QStringList comments;
};
struct ParseResult {
    std::optional<Input> input;
    QVector<Diagnostic> diagnostics;
};
const QMap<QString,QStringList> &sectionArguments();
// Field hints are advisory. Conversion remains authoritative.
QMap<QString,QString> fieldHints(const QString &section);
// One-based source coordinates. Zero denotes absence on that side.
struct DiffLine {int oldLine,newLine;QByteArray bytes;};
struct LineDiff {QList<QByteArray> before;QList<DiffLine> lines;bool fallback=false;};
LineDiff lineDiff(const QByteArray &a,const QByteArray &b);
struct Completion {
    int start=0,end=0;
    QMap<QString,QString> values;
};
Completion completions(const Document &rows,QString section,QString line,int cursor,int number);
QString quote(QString value);
std::optional<Record> scanRecord(QStringView line,Location at);
ParseResult parse(QByteArray bytes,QString file={}, Document *syntax=nullptr);
void convert(const Document &records,ParseResult &result,Location root);
QString activityId(const Activity &task);
QString resourceId(const Resource &resource);
QString timestamp(QDateTime time);
QString executionName(ExecutionStatus status);
QByteArray encode(const Input &input);
QByteArray fingerprint(Input input);
ScheduleResult solve(const Input &input);
QByteArray resultFile(const ScheduleResult &result,const QString &source);
ScheduleResult readResult(const QByteArray &data,const Input &input,const QString &source);
QJsonObject report(const Input &input,const ScheduleResult &result,int task=0,CriticalPathResult *chainOut=nullptr);
QJsonObject compare(const Input &a,const Input &b);
int exitCode(ScheduleStatus status);
}
