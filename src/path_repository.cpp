#include "planforge/database.h"
#include <QSet>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
using namespace pf;
QVariant idValue(std::optional<int> id){return id?QVariant(*id):QVariant(QMetaType::fromType<int>());}
QVariant dateValue(QDate date){return date.isValid()?QVariant(date.toString(Qt::ISODate)):QVariant(QMetaType::fromType<QString>());}
QString text(QString value){return value.isNull()?QStringLiteral(""):value.trimmed();}
QString trade(QString value){value=value.trimmed();return value.isEmpty()?QStringLiteral("杂工"):value;}
void validate(PathNode &node) {node.name=node.name.trimmed();node.notes=text(node.notes);token(node.type);if(node.name.isEmpty())throw std::invalid_argument("路径节点名称不能为空");}
void validate(DatabaseSession &s,PathSegment &p) {
    p.name=p.name.trimmed();p.notes=text(p.notes);token(p.direction);
    if(p.name.isEmpty() || p.fromNodeId==p.toNodeId || p.travelMinutes<5 || !std::isfinite(p.capacity) || p.capacity<=0)throw std::invalid_argument("路段名称、端点、通过时间或容量无效");
    if(p.availableFrom.isValid() && p.availableUntil.isValid() && p.availableFrom>p.availableUntil)throw std::invalid_argument("停用日期不能早于开放日期");
    if(p.activationEventId && p.deactivationEventId && p.activationEventId==p.deactivationEventId)throw std::invalid_argument("开放与停用事件不能相同");
    for(auto event:{p.activationEventId,p.deactivationEventId})if(event){auto rows=s.rows("SELECT task_type FROM tasks WHERE id=?",{*event});if(rows.isEmpty() || rows.first()["task_type"].toString()!="milestone")throw std::invalid_argument("开放与停用条件必须是里程碑事件");}
}
QVariantList segmentValues(const PathSegment &p) {return {p.name,p.fromNodeId,p.toNodeId,token(p.direction),p.travelMinutes,p.notes,int(p.isWorkface),dateValue(p.availableFrom),dateValue(p.availableUntil),idValue(p.activationEventId),idValue(p.deactivationEventId)};}
void validateRoute(DatabaseSession &s,RouteTemplate &route,std::optional<int> id) {
    route.name=route.name.trimmed();route.defaultTrade=trade(route.defaultTrade);route.notes=text(route.notes);
    if(route.name.isEmpty())throw std::invalid_argument("路线名称不能为空");
    auto candidate=route.alternativeRouteId;QSet<int> seen;
    while(candidate) {
        if(candidate==id || seen.contains(*candidate))throw std::invalid_argument("替代路线不能成环");seen.insert(*candidate);
        auto rows=s.rows("SELECT alternative_route_id FROM route_templates WHERE id=?",{*candidate});if(rows.isEmpty())throw std::invalid_argument("替代路线不存在");
        candidate=rows.first()["alternative_route_id"].isNull()?std::nullopt:std::optional<int>(rows.first()["alternative_route_id"].toInt());
    }
}
}
namespace pf {
QVector<PathNode> Database::pathNodes() const {
    QVector<PathNode> result;session([&](DatabaseSession &s){for(const auto &row:s.rows("SELECT * FROM path_nodes ORDER BY name,id"))result.append({row["id"].toInt(),row["name"].toString(),pathNodeType(row["node_type"].toString()),row["notes"].toString()});});return result;
}
int Database::addPathNode(PathNode node) {validate(node);int id=0;session([&](DatabaseSession &s){id=s.execute("INSERT INTO path_nodes(name,node_type,notes) VALUES(?,?,?)",{node.name,token(node.type),node.notes}).lastInsertId().toInt();});return id;}
void Database::updatePathNode(int id,PathNode node){validate(node);session([&](DatabaseSession &s){s.execute("UPDATE path_nodes SET name=?,node_type=?,notes=? WHERE id=?",{node.name,token(node.type),node.notes,id});});}
void Database::deletePathNode(int id){session([&](DatabaseSession &s){if(!s.rows("SELECT 1 FROM path_segments WHERE from_node_id=? OR to_node_id=?",{id,id}).isEmpty())throw std::invalid_argument("该节点仍被路段使用");s.execute("DELETE FROM path_nodes WHERE id=?",{id});});}
QVector<PathSegment> Database::pathSegments() const {
    QVector<PathSegment> result;session([&](DatabaseSession &s){for(const auto &r:s.rows("SELECT ps.*,r.capacity,r.enabled FROM path_segments ps JOIN resources r ON r.id=ps.resource_id ORDER BY ps.name,ps.id")) {
        PathSegment p;p.id=r["id"].toInt();p.name=r["name"].toString();p.fromNodeId=r["from_node_id"].toInt();p.toNodeId=r["to_node_id"].toInt();p.direction=pathDirection(r["direction"].toString());p.capacity=r["capacity"].toDouble();p.travelMinutes=r["travel_minutes"].toInt();p.enabled=r["enabled"].toBool();p.notes=r["notes"].toString();p.isWorkface=r["is_workface"].toBool();p.availableFrom=QDate::fromString(r["available_from"].toString(),Qt::ISODate);p.availableUntil=QDate::fromString(r["available_until"].toString(),Qt::ISODate);p.resourceId=r["resource_id"].toInt();
        if(!r["activation_event_id"].isNull())p.activationEventId=r["activation_event_id"].toInt();if(!r["deactivation_event_id"].isNull())p.deactivationEventId=r["deactivation_event_id"].toInt();result.append(p);
    }});return result;
}
int Database::addPathSegment(PathSegment p) {
    int id=0;session([&](DatabaseSession &s){validate(s,p);int resource=s.execute("INSERT INTO resources(name,resource_type,capacity,enabled,notes) VALUES(?,'access',?,?,?)",{p.name,p.capacity,int(p.enabled),p.notes}).lastInsertId().toInt();auto values=segmentValues(p);values.append(resource);
        id=s.execute("INSERT INTO path_segments(name,from_node_id,to_node_id,direction,travel_minutes,notes,is_workface,available_from,available_until,activation_event_id,deactivation_event_id,resource_id) VALUES(?,?,?,?,?,?,?,?,?,?,?,?)",values).lastInsertId().toInt();});return id;
}
void Database::updatePathSegment(int id,PathSegment p) {
    session([&](DatabaseSession &s){validate(s,p);auto rows=s.rows("SELECT resource_id FROM path_segments WHERE id=?",{id});if(rows.isEmpty())throw std::invalid_argument("路段不存在");auto values=segmentValues(p);values.append(id);
        s.execute("UPDATE path_segments SET name=?,from_node_id=?,to_node_id=?,direction=?,travel_minutes=?,notes=?,is_workface=?,available_from=?,available_until=?,activation_event_id=?,deactivation_event_id=? WHERE id=?",values);
        s.execute("UPDATE resources SET name=?,capacity=?,enabled=?,notes=?,updated_at=CURRENT_TIMESTAMP WHERE id=?",{p.name,p.capacity,int(p.enabled),p.notes,rows.first()["resource_id"]});
    });
}
void Database::deletePathSegment(int id) {
    session([&](DatabaseSession &s){auto rows=s.rows("SELECT resource_id FROM path_segments WHERE id=?",{id});if(rows.isEmpty())return;auto resource=rows.first()["resource_id"];
        if(!s.rows("SELECT 1 FROM route_template_steps WHERE segment_id=?",{id}).isEmpty() || !s.rows("SELECT 1 FROM task_resource_demands WHERE resource_id=?",{resource}).isEmpty())throw std::invalid_argument("路段仍被路线模板或任务使用");
        s.execute("DELETE FROM path_segments WHERE id=?",{id});s.execute("DELETE FROM resources WHERE id=?",{resource});});
}
QVector<CalendarException> Database::pathSegmentCalendarExceptions(int id) const {
    QVector<CalendarException> result;session([&](DatabaseSession &s){for(const auto &r:s.rows("SELECT * FROM path_segment_calendar_exceptions WHERE segment_id=? ORDER BY exception_date",{id}))result.append({QDate::fromString(r["exception_date"].toString(),Qt::ISODate),r["is_available"].toBool(),r["name"].toString()});});return result;
}
void Database::savePathSegmentCalendarException(int id,QDate date,bool available,const QString &name) {
    if(!date.isValid())throw std::invalid_argument("路段日历日期无效");session([&](DatabaseSession &s){s.execute("INSERT INTO path_segment_calendar_exceptions(segment_id,exception_date,is_available,name) VALUES(?,?,?,?) ON CONFLICT(segment_id,exception_date) DO UPDATE SET is_available=excluded.is_available,name=excluded.name",{id,date.toString(Qt::ISODate),int(available),text(name)});});
}
void Database::deletePathSegmentCalendarException(int id,QDate date){session([&](DatabaseSession &s){s.execute("DELETE FROM path_segment_calendar_exceptions WHERE segment_id=? AND exception_date=?",{id,date.toString(Qt::ISODate)});});}
QVector<RouteTemplate> Database::routeTemplates() const {
    QVector<RouteTemplate> result;session([&](DatabaseSession &s){for(const auto &r:s.rows("SELECT * FROM route_templates ORDER BY name,id")){RouteTemplate t;t.id=r["id"].toInt();t.name=r["name"].toString();t.defaultTrade=r["default_trade"].toString();t.notes=r["notes"].toString();if(!r["alternative_route_id"].isNull())t.alternativeRouteId=r["alternative_route_id"].toInt();result.append(t);}});return result;
}
int Database::addRouteTemplate(RouteTemplate route){int id=0;session([&](DatabaseSession &s){validateRoute(s,route,std::nullopt);id=s.execute("INSERT INTO route_templates(name,default_trade,notes,alternative_route_id) VALUES(?,?,?,?)",{route.name,route.defaultTrade,route.notes,idValue(route.alternativeRouteId)}).lastInsertId().toInt();});return id;}
void Database::updateRouteTemplate(int id,RouteTemplate route){session([&](DatabaseSession &s){validateRoute(s,route,id);s.execute("UPDATE route_templates SET name=?,default_trade=?,notes=?,alternative_route_id=? WHERE id=?",{route.name,route.defaultTrade,route.notes,idValue(route.alternativeRouteId),id});});}
void Database::deleteRouteTemplate(int id){session([&](DatabaseSession &s){s.execute("UPDATE route_templates SET alternative_route_id=NULL WHERE alternative_route_id=?",{id});s.execute("DELETE FROM route_templates WHERE id=?",{id});});}
QVector<RouteStep> Database::routeTemplateSteps(int id) const {
    QVector<RouteStep> result;session([&](DatabaseSession &s){for(const auto &r:s.rows("SELECT * FROM route_template_steps WHERE route_id=? ORDER BY sort_order,id",{id}))result.append({r["id"].toInt(),r["route_id"].toInt(),r["segment_id"].toInt(),r["duration_minutes"].toInt(),r["demand_amount"].toDouble(),r["reverse_travel"].toBool(),r["sort_order"].toInt()});});return result;
}
int Database::addRouteTemplateStep(RouteStep step) {
    int id=0;session([&](DatabaseSession &s){auto rows=s.rows("SELECT * FROM path_segments WHERE id=?",{step.segmentId});if(rows.isEmpty())throw std::invalid_argument("路段不存在");auto segment=rows.first();if(step.durationMinutes==0)step.durationMinutes=segment["travel_minutes"].toInt();
        if(step.durationMinutes<5 || !std::isfinite(step.demand) || step.demand<=0)throw std::invalid_argument("路线步骤工期或需求无效");if(step.reverse && segment["direction"].toString()!="two_way")throw std::invalid_argument("单向路段不能反向通行");
        int start=segment[step.reverse?"to_node_id":"from_node_id"].toInt();auto last=s.rows("SELECT rs.reverse_travel,ps.from_node_id,ps.to_node_id FROM route_template_steps rs JOIN path_segments ps ON ps.id=rs.segment_id WHERE rs.route_id=? ORDER BY rs.sort_order DESC,rs.id DESC LIMIT 1",{step.routeId});
        if(!last.isEmpty() && last.first()[last.first()["reverse_travel"].toBool()?"from_node_id":"to_node_id"].toInt()!=start)throw std::invalid_argument("新路段起点必须与上一段终点一致");
        auto order=s.rows("SELECT COALESCE(MAX(sort_order),0)+10 AS next FROM route_template_steps WHERE route_id=?",{step.routeId}).first()["next"];
        id=s.execute("INSERT INTO route_template_steps(route_id,segment_id,sort_order,reverse_travel,duration_minutes,demand_amount) VALUES(?,?,?,?,?,?)",{step.routeId,step.segmentId,order,int(step.reverse),step.durationMinutes,step.demand}).lastInsertId().toInt();});return id;
}
void Database::deleteRouteTemplateStep(int id){session([&](DatabaseSession &s){s.execute("DELETE FROM route_template_steps WHERE id=?",{id});});}
RouteInstance Database::createRouteInstance(int routeId,QString name,std::optional<int> parent,QDateTime constraint) {
    name=cleanTaskName(name);if(name.isEmpty())throw std::invalid_argument("物流作业名称不能为空");RouteInstance result;
    session([&](DatabaseSession &s){
        QVariant constraintValue=constraint.isValid()?QVariant(constraint.date().toString(Qt::ISODate)):QVariant(QMetaType::fromType<QString>());
        if(parent && !constraint.isValid()){auto rows=s.rows("SELECT constraint_start FROM tasks WHERE id=?",{*parent});if(!rows.isEmpty())constraintValue=rows.first()["constraint_start"];}
        auto raw=constraintValue.toString();if(raw.isEmpty())raw=s.rows("SELECT project_start FROM schedule_settings WHERE id=1").first()["project_start"].toString();
        QDate reference=QDate::fromString(raw.left(10),Qt::ISODate);if(!reference.isValid())throw std::invalid_argument("物流作业参考日期无效");
        if(!constraintValue.toString().isEmpty())constraintValue=reference.toString(Qt::ISODate);
        auto eventDate=[&](const QVariant &event)->QDate {
            if(event.isNull())return {};auto rows=s.rows("SELECT t.event_status,t.event_time,tsr.finish FROM tasks t LEFT JOIN schedule_runs sr ON sr.is_current=1 LEFT JOIN task_schedule_results tsr ON tsr.run_id=sr.id AND tsr.task_id=t.id WHERE t.id=?",{event});
            if(rows.isEmpty() || rows.first()["event_status"].toString()=="pending")return {};auto time=rows.first()["event_time"].toString();if(time.isEmpty())time=rows.first()["finish"].toString();return QDate::fromString(time.left(10),Qt::ISODate);
        };
        QVariantMap route;Rows steps;int selected=routeId;QSet<int> visited;
        while(true) {
            if(visited.contains(selected))throw std::invalid_argument("替代路线成环");visited.insert(selected);
            auto routes=s.rows("SELECT * FROM route_templates WHERE id=?",{selected});if(routes.isEmpty())throw std::invalid_argument("路线不存在");route=routes.first();
            steps=s.rows("SELECT rs.*,ps.name AS segment_name,ps.resource_id,ps.available_from,ps.available_until,ps.activation_event_id,ps.deactivation_event_id,r.enabled FROM route_template_steps rs JOIN path_segments ps ON ps.id=rs.segment_id JOIN resources r ON r.id=ps.resource_id WHERE rs.route_id=? ORDER BY rs.sort_order,rs.id",{selected});
            bool available=!steps.isEmpty();
            for(const auto &step:steps) {
                auto from=QDate::fromString(step["available_from"].toString(),Qt::ISODate),until=QDate::fromString(step["available_until"].toString(),Qt::ISODate);
                if(!step["enabled"].toBool() || (from.isValid() && reference<from) || (until.isValid() && reference>until))available=false;
                if(!step["activation_event_id"].isNull()){auto activated=eventDate(step["activation_event_id"]);if(!activated.isValid() || activated>reference)available=false;}
                if(!step["deactivation_event_id"].isNull()){auto deactivated=eventDate(step["deactivation_event_id"]);if(deactivated.isValid() && deactivated<=reference)available=false;}
            }
            if(available)break;if(route["alternative_route_id"].isNull())throw std::invalid_argument("首选路线当前不可用，且没有可用替代路线");selected=route["alternative_route_id"].toInt();
        }
        int next=s.rows("SELECT COALESCE(MAX(sort_order),0)+10 AS next FROM tasks").first()["next"].toInt();
        auto insert=[&](const QString &taskName,int minutes,std::optional<int> taskParent,int order){return s.execute("INSERT INTO tasks(name,trade,duration,duration_days,duration_minutes,task_type,calendar_type,priority,parent_id,constraint_start,notes,sort_order,route_template_id) VALUES(?,?,?,?,?,'logistics','working',50,?,?,'',?,?)",{cleanTaskName(taskName),route["default_trade"],std::max(1,int(std::ceil(minutes/480.0))),minutes/480.0,minutes,idValue(taskParent),constraintValue,order,selected}).lastInsertId().toInt();};
        int total=0;for(const auto &step:steps)total+=step["duration_minutes"].toInt();result.summaryId=insert(name,total,parent,next);int index=0;
        for(const auto &step:steps) {
            ++index;int child=insert(QString::number(index)+". "+step["segment_name"].toString(),step["duration_minutes"].toInt(),result.summaryId,next+index);
            s.execute("INSERT INTO task_resource_demands(task_id,resource_id,demand_amount) VALUES(?,?,?)",{child,step["resource_id"],step["demand_amount"]});
            if(!result.children.isEmpty())s.execute("INSERT INTO dependencies(predecessor_id,successor_id,relation_type,lag_days,lag_unit,constraint_category,source_type) VALUES(?,?,'FS',0,'calendar_day','logistics','route_template')",{result.children.last(),child});result.children.append(child);
        }
    });return result;
}
}
