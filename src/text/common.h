#pragma once
#include "planforge/text/pfl.h"
namespace pf::text {
QJsonObject constraintJson(const QMap<int,QString> &ids,const QMap<int,QString> &resources,
                           int id,const ScheduleConflict &cause,const QString &severity);
struct FieldCondition {QString key;QStringList values;};
FieldCondition fieldCondition(const QString &section,const QString &key);
QString positional(QString section,QString key);
QString targetType(QString section,QString key,QString hint);
bool defines(QString section,QString key);
bool required(QString section,QString key);
bool sameExpandedEdges(const Input &original,const Input &candidate,const QString &section,int oldId,int newId);
// Canonical planning fields without ledger values, used only for scenario diffs.
QByteArray planningRecords(const Input &input);
using CatalogLocations=QMap<QPair<QString,int>,Location>;
void compileCatalog(Input &input,const CatalogLocations &locations);
QString quote(QString value);
inline Record dependencyEdgeRecord(const QString &predecessor,const QString &successor,double lagDays,
                                   LagCalendar calendar,const QString &category,const QString &source){
    Record r;
    r.at.section="DEPENDENCIES";
    r.at.entity=predecessor;
    r.fields["@id"].value=predecessor;
    r.fields["@arrow"].value="->";
    r.fields["@to"].value=successor;
    r.fields["lag_days"].value=QString::number(lagDays,'g',17);
    r.fields["calendar"].value=token(calendar);
    r.fields["category"].value=category;
    r.fields["source"].value=source;
    return r;
}
inline const QStringList modes{"fixed","quantity","physical","estimate"};
inline const QStringList occupations{"full","productive","start","finish","until_release"};
inline const QStringList executions{"unknown","not_started","in_progress","suspended","completed","cancelled"};
inline const QStringList flags{"handed_over","accessible","restricted","protected","closed","accepted"};
inline const QStringList deliveries{"pending","expected","received"};
inline const QString weekdays="Mon,Tue,Wed,Thu,Fri";
inline const QString allDays=weekdays+",Sat,Sun";
inline QString prefix(ResourceType type){
    switch(type){
    case ResourceType::Crew:return "C";
    case ResourceType::Equipment:return "E";
    case ResourceType::Workface:return "S";
    default:return "R";
    }
}
}
