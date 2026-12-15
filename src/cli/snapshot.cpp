#include "snapshot.h"
#include "planforge/result_codec.h"
#include <QJsonDocument>
#include <QJsonArray>
#include "planforge/application.h"
#include "../interval_storage.h"
#include <QTemporaryDir>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QSqlError>
#include <QUuid>
#include <filesystem>
#include <stdexcept>

namespace pf::snapshot {
namespace {
void check(bool ok,QString message){
    if(!ok)throw std::runtime_error(message.toStdString());
}
void consistentCopy(QString source,QString target){
    check(QFileInfo(source).isFile(),"找不到工程文件");
    const auto name=QUuid::createUuid().toString();
    // VACUUM INTO reads a consistent SQLite snapshot, including committed WAL pages.
    QString error;
    {
        auto db=QSqlDatabase::addDatabase("QSQLITE",name);
        db.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=5000");
        db.setDatabaseName(source);
        if(!db.open())error=db.lastError().text();
        else{
            QSqlQuery q(db);
            if(!q.exec("SELECT project_start FROM schedule_settings WHERE id=1") || !q.next())
                error="缺少工程设置，请用 Planforge 检查或升级源库";
            else{
                q.finish();
                q.prepare("VACUUM INTO ?");
                q.addBindValue(target);
                if(!q.exec())error=q.lastError().text();
            }
        }
    }
    QSqlDatabase::removeDatabase(name);
    check(error.isEmpty(),error);
}
text::Input load(Database &db){
    auto p=db.projectSettings();
    text::Input i;
    i.model=SchedulingService(db).loadModel(p);
    i.options=p.scheduleOptions();i.name=p.planName;
    i.sourceRun=db.currentScheduleRunId().value_or(0);
    return i;
}
QVariant nullable(std::optional<int> n){return n?QVariant(*n):QVariant();}
QString date(QDate d){return d.toString(Qt::ISODate);}
QString nonnull(QString s){return s.isNull()?QStringLiteral(""):s;}

void insert(DatabaseSession &s,const text::Input &input,ImportPolicy policy){
    auto &m=input.model;auto &o=input.options;auto &c=m.calendar;
    check(m.availableResources.has_value(),"SQLite 不支持 pool=inferred");
    check(o.crewMaxDailyHours.has_value(),"SQLite 不支持 crew_max_daily_hours=none");
    auto start=c.sessions.first().first;
    check(m.projectStart.time()==start,"PROJECT start 必须为首班起点");
    QStringList sessions;
    for(auto [a,b]:c.sessions)sessions<<a.toString("HH:mm")+"-"+b.toString("HH:mm");
    s.execute("UPDATE schedule_settings SET plan_name=?,project_start=?,weekend_working=?,ignore_noise_restrictions=?,"
              "work_sessions=?,required_finish=?,status_date=?,optimization_goal=?,crew_max_daily_hours=?,crew_max_consecutive_days=?,"
              "resource_leveling_mode=?,auto_recalculate=0 WHERE id=1",
              {nonnull(input.name),date(m.projectStart.date()),int(c.weekendWorking),int(c.ignoreNoiseRestrictions),
               sessions.join(','),date(o.requiredFinish),date(o.statusDate),token(o.optimizationGoal),*o.crewMaxDailyHours,o.crewMaxConsecutiveDays,token(o.resourceLevelingMode)});
    for(auto [d,working]:c.exceptions.asKeyValueRange())
        s.execute("INSERT INTO calendar_exceptions(exception_date,is_working) VALUES(?,?)",{date(d),int(working)});
    auto trade=[&](QString name){
        check(!name.trimmed().isEmpty(),"空工种不能导入");
        s.execute("INSERT OR IGNORE INTO trade_definitions(name,color,sort_order) VALUES(?,'#345678',0)",{name});
    };
    for(const auto &r:*m.availableResources){
        auto id=text::resourceId(r);
        check(!r.activationEventId && !r.deactivationEventId && !r.availableFrom.isValid() &&
              !r.availableUntil.isValid() && !r.isWorkface,id+" 启停门槛和复合作业面需要路径拓扑");
        check(r.demand==1,id+" SQLite 不支持自定义 crew_demand");
        check(r.type!=ResourceType::Resource && r.capacity>0,id+" 资源类型或容量不能保存");
        s.execute("INSERT INTO resources(id,name,resource_type,capacity,enabled,notes) VALUES(?,?,?,?,?,?)",
            {r.id,r.name,token(r.type),r.capacity,int(r.enabled),nonnull(r.notes)});
        for(auto &skill:r.skills){
            trade(skill);s.execute("INSERT INTO crew_skills(resource_id,trade) VALUES(?,?)",{r.id,skill});
        }
        for(auto d:r.dailyCapacity.keys())check(r.availabilityExceptions.contains(d),id+" 每日容量须有同日可用性");
        for(auto [d,v]:r.availabilityExceptions.asKeyValueRange()){
            check(r.type==ResourceType::Crew,id+" 新库仅支持独立班组日历");
            s.execute("INSERT INTO crew_calendar_exceptions(resource_id,exception_date,is_working,daily_capacity) VALUES(?,?,?,?)",
                {r.id,date(d),int(v),r.dailyCapacity.contains(d)?QVariant(r.dailyCapacity[d]):QVariant()});
        }
    }
    s.execute("PRAGMA defer_foreign_keys=ON");
    bool preferences=false;
    for(const auto &a:m.tasks){
        auto id=text::activityId(a);
        if(a.previousDates || a.previousCrewId || a.previousProductiveIntervals){
            check(policy==ImportPolicy::IndependentProject,id+" PREVIOUS_PLAN 不能导入为历史版本");
            // Only imported projects need this input. Never create a synthetic schedule run.
            if(!preferences){
                s.execute("CREATE TABLE imported_plan_preferences ("
                          "task_id INTEGER PRIMARY KEY REFERENCES tasks(id) ON DELETE CASCADE,"
                          "start TEXT, finish TEXT, crew_id INTEGER REFERENCES resources(id) ON DELETE SET NULL,"
                          "intervals TEXT)");
                preferences=true;
            }
            auto span=a.previousDates.value_or(Span{});
            s.execute("INSERT INTO imported_plan_preferences(task_id,start,finish,crew_id,intervals) VALUES(?,?,?,?,?)",
                      {a.id,text::timestamp(span.start),text::timestamp(span.finish),nullable(a.previousCrewId),
                       detail::encodeIntervals(a.previousProductiveIntervals)});
        }
        check(a.crewRequired==(a.type==ActivityType::Construction || a.type==ActivityType::Logistics),id+" crew_required 与数据库任务类型不符");
        check(!a.earliestStart.isValid() || a.earliestStart.time()==start,id+" earliest 只能保存首班时刻");
        trade(a.trade);
        s.execute("INSERT INTO tasks(id,name,trade,duration,duration_days,duration_minutes,task_type,event_status,event_time,"
                  "has_noise,calendar_type,priority,parent_id,constraint_start,notes,spatial_occupancy_mode,traffic_reduction,"
                  "independent_crew,sort_order,manual_order,crew_occupancy) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                  {a.id,a.name,a.trade,std::max(1,int((qint64(a.durationMinutes)+479)/480)),a.durationMinutes/480.,a.durationMinutes,
                   token(a.type),token(a.eventStatus),text::timestamp(a.eventTime),int(a.noisy),token(a.calendar),a.priority,
                   nullable(a.parentId),date(a.earliestStart.date()),nonnull(a.notes),token(a.spatialOccupancy),a.trafficReduction,
                   int(a.independentCrew),a.sortOrder,int(a.manualOrder),int(a.crewOccupancy)});
        auto &p=a.production;
        if(p.mode!=DurationMode::Fixed)
            s.execute("INSERT INTO task_production(task_id,mode,quantity,unit,hourly_rate,efficiency) VALUES(?,?,?,?,?,?)",
                {a.id,int(p.mode),p.quantity,nonnull(p.unit),p.unitsPerCrewHour,p.efficiency});
        for(auto &v:a.resources)
            s.execute("INSERT INTO task_resource_demands(task_id,resource_id,demand_amount,occupancy,phase_minutes,release_event_id) VALUES(?,?,?,?,?,?)",
                {a.id,v.id,v.demand,int(v.occupancy),v.phaseMinutes,nullable(v.releaseEventId)});
        auto &x=a.execution;
        if(x.status!=ExecutionStatus::Unknown){
            s.execute("INSERT INTO activity_execution(task_id,status,actual_start,actual_finish,resume_at,remaining_minutes,"
                      "completed_quantity,intervals,actual_crew_id) VALUES(?,?,?,?,?,?,?,?,?)",
                      {a.id,int(x.status),text::timestamp(x.actualStart),text::timestamp(x.actualFinish),text::timestamp(x.resumeAt),
                       nullable(x.remainingDurationMinutes),x.completedQuantity?QVariant(*x.completedQuantity):QVariant(),
                       detail::encodeIntervals(x.actualWorkIntervals),nullable(x.actualCrewId)});
            for(auto [rid,parts]:x.actualOccupancy.asKeyValueRange())
                s.execute("INSERT INTO actual_occupancy(task_id,resource_id,intervals,demand) VALUES(?,?,?,?)",{a.id,rid,detail::encodeIntervals(parts),x.actualDemand.value(rid,1)});
        }
    }
    for(auto &d:m.dependencies){
        check(d.sourceType=="manual","新库无法重建关系来源 "+d.sourceType);
        s.execute("INSERT INTO dependencies(predecessor_id,successor_id,relation_type,lag_days,lag_unit,constraint_category) VALUES(?,?,'FS',?,?,?)",
            {d.predecessor,d.successor,d.lagDays,token(d.calendar),d.category});
    }
    Database::writeSite(s,m.site);
}
}
QJsonObject migrateFile(const QString &path,const QString &target,bool dry){
    QFileInfo info(target);
    check(dry || (!info.exists() && !info.isSymLink()),"迁移需要新目录");
    QTemporaryDir work;
    check(work.isValid(),work.errorString());
    auto copy=work.filePath("source.db");
    consistentCopy(path,copy);
    QJsonObject archive,counts;
    int userVersion=0;
    {
        DatabaseSession source(copy);
        userVersion=source.rows("PRAGMA user_version").first()["user_version"].toInt();
        auto integrity=source.execute("PRAGMA integrity_check");
        check(integrity.next() && integrity.value(0).toString()=="ok","源库完整性检查失败");
        check(source.rows("PRAGMA foreign_key_check").empty(),"源库存在失效外键");
        for(const auto &table:source.rows("SELECT name FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%' ORDER BY name")){
            const auto name=table["name"].toString();
            auto escaped=name;
            escaped.replace("\"","\"\"");
            QJsonArray rows;
            for(const auto &row:source.rows("SELECT * FROM \""+escaped+"\"")){
                QJsonObject record;
                for(auto [key,v]:row.asKeyValueRange()){
                    if(v.isNull())record[key]=QJsonValue::Null;
                    else if(v.typeId()==QMetaType::QByteArray)
                        record[key]=QJsonObject{{"base64",QString::fromLatin1(v.toByteArray().toBase64())}};
                    else record[key]=QJsonValue::fromVariant(v);
                }
                rows.append(record);
            }
            archive[name]=rows;
            counts[name]=rows.size();
        }
    }
    for(const auto &item:archive["dependencies"].toArray()){
        auto link=item.toObject();
        auto type=link["relation_type"].toString("FS");
        check(type=="FS",QString("旧关系 %1 使用 %2，当前引擎仅支持末级任务之间的 FS").arg(link["id"].toInt()).arg(type));
    }
    Database db(copy);
    auto input=load(db);
    input.sourceDb=QFileInfo(path).fileName();
    auto &c=input.catalog;
    for(const auto &p:db.processTemplates()){
        c.processes[p.id]=p;
        if(auto standard=db.productionStandard(p.id))c.standards[p.id]=*standard;
        for(const auto &step:db.workTemplateSteps(p.id))c.steps[step.id]=step;
        for(const auto &d:db.workTemplateStepDependencies(p.id))c.stepLinks[d.id]=d;
    }
    for(const auto &d:db.processTemplateDependencies())c.processLinks[d.id]=d;
    for(const auto &v:db.trades())c.trades[v.name]=v;
    for(const auto &v:db.calendarExceptions())c.holidays[v.date]=v.name;
    for(const auto &v:db.resources(ResourceType::Crew))
        for(const auto &e:db.crewCalendarExceptions(v.id))c.exceptions[{v.id,e.date}]=e.name;
    for(const auto &v:db.pathNodes())c.nodes[v.id]=v;
    for(const auto &v:db.pathSegments()){
        c.segments[v.id]=v;
        for(const auto &e:db.pathSegmentCalendarExceptions(v.id))c.exceptions[{v.resourceId,e.date}]=e.name;
    }
    for(const auto &v:db.routeTemplates()){
        c.routes[v.id]=v;
        for(const auto &step:db.routeTemplateSteps(v.id))c.routeSteps[step.id]=step;
    }
    const auto bytes=text::encode(input);
    auto parsed=text::parse(bytes,path);
    if(!parsed.input)check(false,"迁移结果无法读回 "+parsed.diagnostics.first().message);
    check(text::encode(*parsed.input)==bytes,"工程往返不一致");
    auto digest=text::fingerprint(input);
    check(digest==text::fingerprint(*parsed.input),"迁移前后求解输入不一致");
    auto before=text::solve(input),after=text::solve(*parsed.input);
    before.search.elapsedMs=after.search.elapsedMs=0;
    check(encodeSchedule(before)==encodeSchedule(after),"迁移前后排程不一致");
    QJsonArray tasks,resources;
    for(const auto &a:input.model.tasks)tasks.append(text::activityId(a));
    for(const auto &r:*input.model.availableResources)resources.append(text::resourceId(r));
    QJsonObject report{{"migration_version",1},{"sqlite_user_version",userVersion},
        {"task_ids",tasks},{"resource_ids",resources},{"processes",c.processes.size()},
        {"steps",c.steps.size()},{"routes",c.routes.size()},{"segments",c.segments.size()},{"source",QFileInfo(path).absoluteFilePath()},
        {"status",dry?"dry_run":"migrated"},{"source_counts",counts},
        {"tasks",input.model.tasks.size()},{"dependencies",input.model.dependencies.size()},
        {"resources",input.model.availableResources->size()},{"source_run",input.sourceRun},
        {"input_sha256",QString::fromLatin1(digest.toHex())},{"schedule_equal",true},
        {"warning","当前参考计划写入 PREVIOUS_PLAN。旧历史、到货备忘和原表字段保存在 legacy.json，历史缺少原始输入时不能复现。"}};
    if(dry)return report;
    QTemporaryDir stage(info.absoluteDir().filePath(".migration-XXXXXX"));
    check(stage.isValid(),stage.errorString());
    auto write=[&](QString name,const QByteArray &data){
        QFile file(stage.filePath(name));
        check(file.open(QIODevice::WriteOnly) && file.write(data)==data.size() && file.flush(),"迁移写入失败 "+name);
        file.close();
        check(file.open(QIODevice::ReadOnly) && file.readAll()==data,"迁移校验失败 "+name);
    };
    write("project.pfl",bytes);
    write("legacy.json",QJsonDocument(archive).toJson());
    write("migration.json",QJsonDocument(report).toJson());
    check(QDir().rename(stage.path(),info.absoluteFilePath()),"无法发布迁移目录");
    stage.setAutoRemove(false);
    return report;
}
QByteArray exportFile(QString path){
    QTemporaryDir dir;check(dir.isValid(),dir.errorString());
    auto copy=dir.filePath("snapshot.db");
    consistentCopy(path,copy);
    Database db(copy);
    db.session([](DatabaseSession &s){
        check(s.rows("PRAGMA foreign_key_check").isEmpty(),"数据库有失效外键");
    });
    auto input=load(db);input.sourceDb=QFileInfo(path).fileName();
    auto bytes=text::encode(input);
    auto decoded=text::parse(bytes,path);
    if(!decoded.input)check(false,"快照无法无损表示 "+decoded.diagnostics.first().message);
    check(text::encode(*decoded.input)==bytes,"规范快照读回不一致");
    return "# PFL v1 scheduling snapshot only\n"+bytes;
}
QJsonObject importFile(text::Input input,QString target,bool dry,ImportPolicy policy){
    QFileInfo info(target);
    check(!info.exists() && !info.isSymLink(),"禁止覆盖已有目标");
    for(auto suffix:{"-wal","-shm","-journal"})
        check(!QFileInfo::exists(target+suffix),"目标存在 SQLite 辅助文件");
    QTemporaryDir dir(info.absoluteDir().filePath(".pfl-XXXXXX"));
    check(dir.isValid(),dir.errorString());
    auto tmp=dir.filePath("import.db");
    input.model=SchedulingEngine::normalize(input.model,input.options);
    Database db(tmp);
    if(policy==ImportPolicy::IndependentProject){
        // The preview requires confirmation before detaching expanded links from templates.
        for(auto &link:input.model.dependencies)link.sourceType="manual";
    }
    db.session([&](DatabaseSession &session){insert(session,input,policy);});
    Database reopened(tmp);
    auto readback=load(reopened);
    input.sourceDb.clear();input.sourceRun=0;input.comments.clear();
    auto expected=text::encode(input).split('\n'),actual=text::encode(readback).split('\n');
    if(expected!=actual){
        int i=0;while(i<expected.size() && i<actual.size() && expected[i]==actual[i])++i;
        check(false,"SQLite 读回不一致，无法导入 "+QString::fromUtf8(expected.value(i)));
    }
    if(!dry){
        // A hard link publishes the complete, closed file without a replace race.
        std::error_code error;
        std::filesystem::create_hard_link(QFileInfo(tmp).filesystemFilePath(),info.filesystemFilePath(),error);
        check(!error,"无法原子创建新文件，请检查目标、权限和文件系统硬链接支持");
    }
    auto &m=input.model;
    return {{"result_schema_version",1},{"status",dry?"dry_run":"imported"},{"tasks",m.tasks.size()},
        {"resources",m.availableResources->size()},{"materials",m.site.materials.size()},{"dependencies",m.dependencies.size()},
        {"warning","独立求解快照，现场记录来自输入文件，不含模板、路径拓扑或历史版本。未发布计划，自动重排关闭。"}};
}
}
