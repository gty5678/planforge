#include "planforge/database.h"
#include "planforge/site_conditions.h"

namespace pf {
SiteConditions Database::siteConditions() const {
    SiteConditions site;
    session([&](DatabaseSession &session){
        for(const auto &row:session.rows("SELECT * FROM materials ORDER BY id"))
            site.materials.append({row["id"].toInt(),row["name"].toString(),row["unit"].toString(),QDateTime::fromString(row["opening_at"].toString(),Qt::ISODateWithMs),row["opening_stock"].toDouble()});
        for(const auto &row:session.rows("SELECT * FROM stock_entries ORDER BY rowid"))
            site.stock.append({row["material_id"].toInt(),StockKind(row["kind"].toInt()),row["quantity"].toDouble(),row["unit"].toString(),QDateTime::fromString(row["entry_time"].toString(),Qt::ISODateWithMs),row["task_id"].toInt()});
        for(const auto &row:session.rows("SELECT * FROM space_rules ORDER BY rowid")){
            auto &rules=row["requirement"].toBool()?site.spaceRequirements:site.spaceChanges;
            rules.append({row["space_id"].toInt(),SpaceFlag(row["flag"].toInt()),row["value"].toBool(),row["task_id"].toInt(),QDateTime::fromString(row["confirmed_at"].toString(),Qt::ISODateWithMs)});
        }
    });return site;
}
void Database::saveSiteConditions(const SiteConditions &site){
    auto settings=projectSettings();auto calendar=settings.calendar();
    validateSite({tasks(),dependencies(),civil(settings.projectStart,calendar.sessions.first().first),calendar,resources(),site},settings.scheduleOptions());
    session([&](DatabaseSession &session){writeSite(session,site);});
}
void Database::writeSite(DatabaseSession &session,const SiteConditions &site){
        session.execute("DELETE FROM space_rules");
        session.execute("DELETE FROM stock_entries");session.execute("DELETE FROM materials");
        for(const auto &material:site.materials)
            session.execute("INSERT INTO materials(id,name,unit,opening_at,opening_stock) VALUES(?,?,?,?,?)",
                {material.id,material.name,material.unit,material.openingAt.toString(Qt::ISODateWithMs),material.openingStock});
        for(const auto &entry:site.stock)
            session.execute("INSERT INTO stock_entries(material_id,kind,quantity,unit,entry_time,task_id) VALUES(?,?,?,?,?,?)",
                {entry.materialId,int(entry.kind),entry.quantity,entry.unit,entry.time.toString(Qt::ISODateWithMs),entry.taskId?QVariant(entry.taskId):QVariant()});
        for(bool requirement:{false,true})for(const auto &rule:requirement?site.spaceRequirements:site.spaceChanges)
            session.execute("INSERT INTO space_rules(space_id,flag,value,task_id,confirmed_at,requirement) VALUES(?,?,?,?,?,?)",
                {rule.spaceId,int(rule.flag),int(rule.value),rule.taskId?QVariant(rule.taskId):QVariant(),rule.confirmedAt.toString(Qt::ISODateWithMs),int(requirement)});
}
QString Database::currentTimeline() const {
    QString text;
    session([&](DatabaseSession &session){
        auto rows=session.rows("SELECT timeline FROM schedule_audit JOIN schedule_runs ON id=run_id WHERE is_current=1");
        if(!rows.isEmpty())text=rows.first()["timeline"].toString();
    });return text;
}
}
