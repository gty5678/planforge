#pragma once
#include "planforge/text/pfl.h"
namespace pf::text {
// Canonical planning fields without ledger values, used only for scenario diffs.
QByteArray planningRecords(const Input &input);
using CatalogLocations=QMap<QPair<QString,int>,Location>;
void compileCatalog(Input &input,const CatalogLocations &locations);
QString quote(QString value);
inline const QStringList modes{"fixed","quantity","physical"};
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
