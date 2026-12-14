#include "planforge/database.h"
#include "workface_binding.h"
#include <QSet>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <set>

namespace {
using namespace pf;
QString normalizedTrade(QString value){value=value.trimmed();return value.isEmpty()?QStringLiteral("杂工"):value;}
QString text(QString value){return value.isNull()?QStringLiteral(""):value.trimmed();}
void normalize(ProcessTemplate &p) {
    p.name=p.name.trimmed();if(p.name.isEmpty())throw std::invalid_argument("工序名称不能为空");p.defaultTrade=normalizedTrade(p.defaultTrade);p.notes=text(p.notes);
}
void normalize(WorkTemplateStep &s) {
    s.name=s.name.trimmed();if(s.name.isEmpty())throw std::invalid_argument("步骤名称不能为空");
    token(s.type);token(s.role);token(s.calendar);token(s.eventStatus);
    if(s.type==ActivityType::Milestone) {
        s.durationMinutes=0;s.noisy=false;
        if(s.eventStatus!=EventStatus::Derived && s.eventStatus!=EventStatus::Pending)throw std::invalid_argument("模板事件默认只能为前序推导或待发生");
    } else {if(s.durationMinutes<5)throw std::invalid_argument("非事件步骤不能少于五分钟");s.eventStatus=EventStatus::Derived;}
    s.defaultTrade=normalizedTrade(s.defaultTrade);s.notes=text(s.notes);
}
void validateRelation(const Dependency &d) {
    token(d.calendar);
    if(d.predecessor==d.successor || !std::isfinite(d.lagDays) || d.lagDays<0)throw std::invalid_argument("模板关系参数无效");
    const QStringList categories{"process","material","drawing","inspection","handover","legal","logistics"};
    if(!categories.contains(d.category))throw std::invalid_argument("未知关系类别");
}
void rejectCycle(const Rows &edges,int predecessor,int successor) {
    QMap<int,QVector<int>> graph;
    for(const auto &row:edges)graph[row["predecessor"].toInt()].append(row["successor"].toInt());
    QSet<int> seen;QVector<int> pending{successor};
    while(!pending.isEmpty()) {int id=pending.takeLast();if(id==predecessor)throw std::invalid_argument("模板关系会形成循环");if(seen.contains(id))continue;seen.insert(id);pending+=graph[id];}
}
Dependency dependency(const QVariantMap &row,const QString &pred,const QString &succ) {
    Dependency d;d.id=row["id"].toInt();d.predecessor=row[pred].toInt();d.successor=row[succ].toInt();d.lagDays=row["lag_days"].toDouble();d.calendar=lagCalendar(row["lag_unit"].toString());d.category=row["constraint_category"].toString();return d;
}
int syncWork(DatabaseSession &s) {
    s.execute("DELETE FROM dependencies WHERE source_type='work_template'");
    auto rules=s.rows("SELECT * FROM work_template_step_dependencies ORDER BY id");
    QMap<QPair<int,int>,int> steps;
    for(const auto &row:s.rows("SELECT id,template_instance_id,work_template_step_id FROM tasks WHERE template_instance_id IS NOT NULL AND work_template_step_id IS NOT NULL"))steps[{row["template_instance_id"].toInt(),row["work_template_step_id"].toInt()}]=row["id"].toInt();
    QMap<int,QVector<int>> instances;
    for(const auto &row:s.rows("SELECT id,process_template_id FROM tasks WHERE template_instance_id=id AND process_template_id IS NOT NULL"))instances[row["process_template_id"].toInt()].append(row["id"].toInt());
    int generated=0;
    for(const auto &rule:rules)for(int instance:instances[rule["template_id"].toInt()]) {
        auto a=qMakePair(instance,rule["predecessor_step_id"].toInt()),b=qMakePair(instance,rule["successor_step_id"].toInt());
        if(!steps.contains(a) || !steps.contains(b))continue;
        auto q=s.execute("INSERT OR IGNORE INTO dependencies(predecessor_id,successor_id,relation_type,lag_days,lag_unit,constraint_category,source_type,work_template_step_relation_id) VALUES(?,?,'FS',?,?,?,'work_template',?)",{steps[a],steps[b],rule["lag_days"],rule["lag_unit"],rule["constraint_category"],rule["id"]});generated+=std::max(0,int(q.numRowsAffected()));
    }
    return generated;
}
}
namespace pf {
QVector<ProcessTemplate> Database::processTemplates() const {
    QVector<ProcessTemplate> result;session([&](DatabaseSession &s){for(const auto &r:s.rows("SELECT * FROM process_templates ORDER BY name,id"))result.append({r["id"].toInt(),r["name"].toString(),r["default_trade"].toString(),r["notes"].toString()});});return result;
}
std::optional<ProductionModel> Database::productionStandard(int templateId) const {
    std::optional<ProductionModel> result;
    session([&](DatabaseSession &session){
        auto rows=session.rows("SELECT * FROM process_productivity WHERE template_id=?",{templateId});
        if(rows.isEmpty())return;
        const auto &row=rows.first();result=ProductionModel{DurationMode::QuantityDriven,0,row["unit"].toString(),row["hourly_rate"].toDouble(),row["efficiency"].toDouble()};
    });return result;
}
int Database::addProcessTemplate(ProcessTemplate p) {
    normalize(p);int id=0;session([&](DatabaseSession &s){id=s.execute("INSERT INTO process_templates(name,default_trade,notes) VALUES(?,?,?)",{p.name,p.defaultTrade,p.notes}).lastInsertId().toInt();});return id;
}
// Copy definitions as a snapshot; project tasks and cross-template links stay local.
int Database::copyProcessTemplateFrom(const Database &source,int templateId) {
    Rows templates,steps,rules,standards;
    source.session([&](DatabaseSession &s){
        templates=s.rows("SELECT * FROM process_templates WHERE id=?",{templateId});
        standards=s.rows("SELECT * FROM process_productivity WHERE template_id=?",{templateId});
        steps=s.rows("SELECT * FROM work_template_steps WHERE template_id=? ORDER BY sort_order,id",{templateId});
        rules=s.rows("SELECT * FROM work_template_step_dependencies WHERE template_id=? ORDER BY id",{templateId});
    });
    if(templates.isEmpty())throw std::invalid_argument("来源工序不存在");
    int id=0;
    session([&](DatabaseSession &s){
        const auto &p=templates.first();
        QString name=p["name"].toString(),base=name;int suffix=2;
        while(!s.rows("SELECT 1 FROM process_templates WHERE name=?",{name}).isEmpty())name=base+QStringLiteral("（副本 %1）").arg(suffix++);
        id=s.execute("INSERT INTO process_templates(name,default_trade,notes) VALUES(?,?,?)",{name,p["default_trade"],p["notes"]}).lastInsertId().toInt();
        for(const auto &standard:standards)s.execute("INSERT INTO process_productivity(template_id,unit,hourly_rate,efficiency) VALUES(?,?,?,?)",{id,standard["unit"],standard["hourly_rate"],standard["efficiency"]});
        QMap<int,int> ids;
        for(const auto &step:steps)ids[step["id"].toInt()]=s.execute("INSERT INTO work_template_steps(template_id,name,task_type,role,default_trade,duration_minutes,calendar_type,has_noise,sort_order,notes,event_status) VALUES(?,?,?,?,?,?,?,?,?,?,?)",{id,step["name"],step["task_type"],step["role"],step["default_trade"],step["duration_minutes"],step["calendar_type"],step["has_noise"],step["sort_order"],step["notes"],step["event_status"]}).lastInsertId().toInt();
        for(const auto &r:rules)s.execute("INSERT INTO work_template_step_dependencies(template_id,predecessor_step_id,successor_step_id,relation_type,lag_days,lag_unit,constraint_category) VALUES(?,?,?,'FS',?,?,?)",{id,ids.value(r["predecessor_step_id"].toInt()),ids.value(r["successor_step_id"].toInt()),r["lag_days"],r["lag_unit"],r["constraint_category"]});
    });return id;
}
void Database::updateProcessTemplate(int id,ProcessTemplate p) {normalize(p);session([&](DatabaseSession &s){s.execute("UPDATE process_templates SET name=?,default_trade=?,notes=?,updated_at=CURRENT_TIMESTAMP WHERE id=?",{p.name,p.defaultTrade,p.notes,id});});}
void Database::deleteProcessTemplate(int id) {
    session([&](DatabaseSession &s){
        s.execute("DELETE FROM dependencies WHERE source_type='work_template' AND work_template_step_relation_id IN (SELECT id FROM work_template_step_dependencies WHERE template_id=?)",{id});
        s.execute("DELETE FROM dependencies WHERE source_type='process_template' AND template_relation_id IN (SELECT id FROM process_template_dependencies WHERE predecessor_template_id=? OR successor_template_id=?)",{id,id});
        s.execute("UPDATE tasks SET process_template_id=NULL WHERE process_template_id=?",{id});
        s.execute("DELETE FROM process_template_dependencies WHERE predecessor_template_id=? OR successor_template_id=?",{id,id});
        s.execute("DELETE FROM work_template_step_dependencies WHERE template_id=?",{id});
        s.execute("UPDATE tasks SET work_template_step_id=NULL WHERE work_template_step_id IN (SELECT id FROM work_template_steps WHERE template_id=?)",{id});
        s.execute("DELETE FROM work_template_steps WHERE template_id=?",{id});s.execute("DELETE FROM process_templates WHERE id=?",{id});
    });
}
QVector<Dependency> Database::processTemplateDependencies() const {
    QVector<Dependency> result;session([&](DatabaseSession &s){for(const auto &row:s.rows("SELECT * FROM process_template_dependencies ORDER BY id"))result.append(dependency(row,"predecessor_template_id","successor_template_id"));});return result;
}
int Database::addProcessTemplateDependency(const Dependency &d) {
    validateRelation(d);int id=0;
    session([&](DatabaseSession &s){rejectCycle(s.rows("SELECT predecessor_template_id AS predecessor,successor_template_id AS successor FROM process_template_dependencies"),d.predecessor,d.successor);
        id=s.execute("INSERT INTO process_template_dependencies(predecessor_template_id,successor_template_id,relation_type,lag_days,lag_unit,constraint_category) VALUES(?,?,'FS',?,?,?)",{d.predecessor,d.successor,d.lagDays,token(d.calendar),d.category}).lastInsertId().toInt();});return id;
}
void Database::deleteProcessTemplateDependency(int id) {session([&](DatabaseSession &s){s.execute("DELETE FROM dependencies WHERE source_type='process_template' AND template_relation_id=?",{id});s.execute("DELETE FROM process_template_dependencies WHERE id=?",{id});});}
QVector<WorkTemplateStep> Database::workTemplateSteps(int id) const {
    QVector<WorkTemplateStep> result;
    session([&](DatabaseSession &s){for(const auto &r:s.rows("SELECT * FROM work_template_steps WHERE template_id=? ORDER BY sort_order,id",{id})) {
        WorkTemplateStep step;step.id=r["id"].toInt();step.templateId=r["template_id"].toInt();step.name=r["name"].toString();step.type=activityType(r["task_type"].toString());step.role=stepRole(r["role"].toString());step.defaultTrade=r["default_trade"].toString();step.durationMinutes=r["duration_minutes"].toInt();step.calendar=calendarType(r["calendar_type"].toString());step.noisy=r["has_noise"].toBool();step.notes=r["notes"].toString();step.eventStatus=eventStatus(r["event_status"].toString());step.sortOrder=r["sort_order"].toInt();result.append(step);
    }});return result;
}
int Database::addWorkTemplateStep(WorkTemplateStep step) {
    normalize(step);int id=0;
    session([&](DatabaseSession &s){
        if(s.rows("SELECT 1 FROM process_templates WHERE id=?",{step.templateId}).isEmpty())throw std::invalid_argument("所属作业模板不存在");
        auto order=s.rows("SELECT COALESCE(MAX(sort_order),0)+10 AS next FROM work_template_steps WHERE template_id=?",{step.templateId}).first()["next"];
        id=s.execute("INSERT INTO work_template_steps(template_id,name,task_type,role,default_trade,duration_minutes,calendar_type,has_noise,sort_order,notes,event_status) VALUES(?,?,?,?,?,?,?,?,?,?,?)",{step.templateId,step.name,token(step.type),token(step.role),step.defaultTrade,step.durationMinutes,token(step.calendar),int(step.noisy),order,step.notes,token(step.eventStatus)}).lastInsertId().toInt();
    });return id;
}
void Database::updateWorkTemplateStep(int id,WorkTemplateStep step) {
    normalize(step);session([&](DatabaseSession &s){s.execute("UPDATE work_template_steps SET name=?,task_type=?,role=?,default_trade=?,duration_minutes=?,calendar_type=?,has_noise=?,notes=?,event_status=? WHERE id=?",{step.name,token(step.type),token(step.role),step.defaultTrade,step.durationMinutes,token(step.calendar),int(step.noisy),step.notes,token(step.eventStatus),id});});
}
void Database::deleteWorkTemplateStep(int id) {
    session([&](DatabaseSession &s){
        s.execute("DELETE FROM dependencies WHERE source_type='work_template' AND work_template_step_relation_id IN (SELECT id FROM work_template_step_dependencies WHERE predecessor_step_id=? OR successor_step_id=?)",{id,id});
        s.execute("DELETE FROM work_template_step_dependencies WHERE predecessor_step_id=? OR successor_step_id=?",{id,id});s.execute("UPDATE tasks SET work_template_step_id=NULL WHERE work_template_step_id=?",{id});s.execute("DELETE FROM work_template_steps WHERE id=?",{id});
    });
}
QVector<Dependency> Database::workTemplateStepDependencies(int id) const {
    QVector<Dependency> result;session([&](DatabaseSession &s){for(const auto &row:s.rows("SELECT * FROM work_template_step_dependencies WHERE template_id=? ORDER BY id",{id}))result.append(dependency(row,"predecessor_step_id","successor_step_id"));});return result;
}
int Database::addWorkTemplateStepDependency(int templateId,const Dependency &d) {
    validateRelation(d);int id=0;
    session([&](DatabaseSession &s){
        auto steps=s.rows("SELECT id,template_id FROM work_template_steps WHERE id IN (?,?)",{d.predecessor,d.successor});
        if(steps.size()!=2 || steps[0]["template_id"].toInt()!=templateId || steps[1]["template_id"].toInt()!=templateId)throw std::invalid_argument("两个步骤必须属于同一作业模板");
        rejectCycle(s.rows("SELECT predecessor_step_id AS predecessor,successor_step_id AS successor FROM work_template_step_dependencies WHERE template_id=?",{templateId}),d.predecessor,d.successor);
        id=s.execute("INSERT INTO work_template_step_dependencies(template_id,predecessor_step_id,successor_step_id,relation_type,lag_days,lag_unit,constraint_category) VALUES(?,?,?,'FS',?,?,?)",{templateId,d.predecessor,d.successor,d.lagDays,token(d.calendar),d.category}).lastInsertId().toInt();
    });return id;
}
void Database::deleteWorkTemplateStepDependency(int id) {session([&](DatabaseSession &s){s.execute("DELETE FROM dependencies WHERE source_type='work_template' AND work_template_step_relation_id=?",{id});s.execute("DELETE FROM work_template_step_dependencies WHERE id=?",{id});});}
int Database::createWorkTemplateInstance(int templateId,QString name,std::optional<int> parentId,QDateTime constraint) {
    name=cleanTaskName(name);if(name.isEmpty())throw std::invalid_argument("作业实例名称不能为空");int root=0;
    session([&](DatabaseSession &s){
        auto templates=s.rows("SELECT * FROM process_templates WHERE id=?",{templateId});if(templates.isEmpty())throw std::invalid_argument("作业模板不存在");const auto &p=templates.first();
        auto steps=s.rows("SELECT * FROM work_template_steps WHERE template_id=? ORDER BY sort_order,id",{templateId});if(steps.isEmpty())throw std::invalid_argument("作业模板没有步骤");
        QVariant date=constraint.isValid()?QVariant(constraint.date().toString(Qt::ISODate)):QVariant(QMetaType::fromType<QString>());
        if(parentId && !constraint.isValid()) {auto parent=s.rows("SELECT constraint_start FROM tasks WHERE id=?",{*parentId});if(!parent.isEmpty())date=parent.first()["constraint_start"];}
        if(!date.toString().isEmpty()){
            auto day=QDate::fromString(date.toString().left(10),Qt::ISODate);if(!day.isValid())throw std::invalid_argument("作业实例最早开始日期无效");date=day.toString(Qt::ISODate);
        }
        auto order=s.rows("SELECT COALESCE(MAX(sort_order),0)+10 AS next FROM tasks").first()["next"];int total=0;for(const auto &step:steps)total+=step["duration_minutes"].toInt();
        root=s.execute("INSERT INTO tasks(parent_id,name,trade,duration,duration_days,duration_minutes,task_type,calendar_type,priority,constraint_start,sort_order,notes,process_template_id) VALUES(?,?,?,?,?,?,'work','working',50,?,?,?,?)",{parentId?QVariant(*parentId):QVariant(QMetaType::fromType<int>()),name,normalizedTrade(p["default_trade"].toString()),std::max(1,int(std::ceil(total/480.0))),total/480.0,total,date,order,QStringLiteral("由作业模板“")+p["name"].toString()+QStringLiteral("”创建"),templateId}).lastInsertId().toInt();
        s.execute("UPDATE tasks SET template_instance_id=? WHERE id=?",{root,root});
        int index=0;
        for(const auto &step:steps) {
            int minutes=step["duration_minutes"].toInt();
            s.execute("INSERT INTO tasks(parent_id,name,trade,duration,duration_days,duration_minutes,task_type,event_status,has_noise,calendar_type,priority,constraint_start,sort_order,notes,process_template_id,work_template_step_id,template_instance_id) VALUES(?,?,?,?,?,?,?,?,?,?,50,?,?,?,?,?,?)",{root,cleanTaskName(step["name"].toString()),step["default_trade"],std::max(1,int(std::ceil(minutes/480.0))),minutes/480.0,minutes,step["task_type"],step["event_status"],step["has_noise"],step["calendar_type"],date,(++index)*10,step["notes"],templateId,step["id"],root});
        }
        syncWork(s);
    });return root;
}
int Database::syncWorkTemplateDependencies(){int count=0;session([&](DatabaseSession &s){count=syncWork(s);});return count;}
int Database::syncProcessTemplateDependencies() {
    int generated=0;
    session([&](DatabaseSession &s){
        s.execute("DELETE FROM dependencies WHERE source_type='process_template'");
        auto rules=s.rows("SELECT * FROM process_template_dependencies ORDER BY id");
        const auto tasks=s.rows("SELECT id,parent_id,process_template_id,template_instance_id FROM tasks WHERE process_template_id IS NOT NULL ORDER BY sort_order,id");
        QHash<int,QVector<int>> children;
        for(const auto &row:s.rows("SELECT id,parent_id FROM tasks WHERE parent_id IS NOT NULL ORDER BY sort_order,id"))
            children[row["parent_id"].toInt()].append(row["id"].toInt());
        QHash<int,QVector<int>> workfaces;
        for(const auto &binding:taskWorkfaces(s))
            workfaces[binding["task_id"].toInt()].append(binding["workface_id"].toInt());

        struct Group {
            QVector<int> unbound;
            QVector<QPair<int,int>> spatial;
            QHash<int,QVector<int>> byWorkface;
        };
        QSet<int> workflows;
        for(const auto &task:tasks)
            if(task["template_instance_id"]==task["id"]) workflows.insert(task["id"].toInt());

        // Parent and workface identify the local chain. Match by identity so task
        // order and incomplete workface coverage cannot connect different areas.
        using Scope=std::optional<int>;
        QMap<QPair<Scope,int>,Group> groups;
        std::set<Scope> scopes;
        for(const auto &task:tasks) {
            const Scope scope=task["parent_id"].isNull()?std::nullopt:Scope(task["parent_id"].toInt());
            scopes.insert(scope);
            const int id=task["id"].toInt();
            auto &group=groups[{scope,task["process_template_id"].toInt()}];
            const auto parts=children.value(id);
            const auto candidates=parts.isEmpty()?QVector<int>{id}:parts;
            bool hasWorkface=false;
            if(!workflows.contains(id)) for(int candidate:candidates) {
                const auto faces=workfaces.value(candidate);
                hasWorkface|=!faces.isEmpty();
                if(faces.size()!=1 || children.contains(candidate)) continue;
                group.spatial.append({faces.first(),candidate});
                group.byWorkface[faces.first()].append(candidate);
            }
            if(!hasWorkface) group.unbound.append(id);
        }
        for(const auto &rule:rules) {
            const auto insert=[&](int left,int right) {
                auto q=s.execute("INSERT OR IGNORE INTO dependencies(predecessor_id,successor_id,relation_type,lag_days,lag_unit,constraint_category,source_type,template_relation_id) VALUES(?,?,'FS',?,?,?,'process_template',?)",
                    {left,right,rule["lag_days"],rule["lag_unit"],rule["constraint_category"],rule["id"]});
                generated+=std::max(0,int(q.numRowsAffected()));
            };
            for(auto scope:scopes) {
                const auto before=groups.constFind({scope,rule["predecessor_template_id"].toInt()});
                const auto after=groups.constFind({scope,rule["successor_template_id"].toInt()});
                if(before==groups.cend() || after==groups.cend()) continue;
                for(const auto &[face,left]:before->spatial) {
                    const auto right=after->byWorkface.constFind(face);
                    if(right!=after->byWorkface.cend() && right->size()==1 && before->byWorkface.value(face).size()==1)
                        insert(left,right->first());
                }
                // Existing chains without workface bindings keep their positional matching.
                for(qsizetype i=0;i<std::min(before->unbound.size(),after->unbound.size());++i) {
                    const int left=before->unbound[i],right=after->unbound[i];
                    const auto a=children.value(left),b=children.value(right);
                    if(a.isEmpty() && b.isEmpty()) insert(left,right);
                    else if(!a.isEmpty() && !b.isEmpty() && workflows.contains(left) && workflows.contains(right))
                        insert(a.last(),b.first());
                    else if(!a.isEmpty() && a.size()==b.size())
                        for(qsizetype j=0;j<a.size();++j) insert(a[j],b[j]);
                }
            }
        }
    });return generated;
}
}
