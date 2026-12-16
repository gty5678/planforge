#include "common.h"
#include <QRegularExpression>

namespace pf::text {
QMap<QString,QString> fieldHints(const QString &section){
    static const QMap<QString,QString> hints{
        {"FORMAT","version:1"},
        {"PROJECT","name:string start:datetime data_date:date required_finish:date objective:stable/earliest/continuity resource_leveling:delay/allow_overload crew_max_daily_hours:number crew_max_consecutive_days:int pool:explicit/inferred"},
        {"CALENDAR","workdays:days sessions:intervals ignore_noise:bool"},
        {"CALENDAR_EXCEPTIONS","working:bool name:string"},
        {"TRADES","name:string color:string sort_order:int"},
        {"RESOURCE_AVAILABILITY","available:bool name:string"},
        {"RESOURCE_CAPACITY","capacity:int"},
        {"ACTUAL_WORK","start:datetime finish:datetime"},
        {"ACTUAL_OCCUPANCY","start:datetime finish:datetime demand:number"},
        {"PREVIOUS_PLAN","start:datetime finish:datetime crew:crew"},
        {"DELIVERIES","quantity:number unit:string status:pending/expected/received source:EVENTS time:datetime"},
        {"MATERIAL_DEMANDS","quantity:number unit:string"},
        {"ACTUAL_CONSUMPTION","quantity:number unit:string time:datetime"},
        {"RESOURCES","name:string type:crew/equipment/workface/access/inspector/resource capacity:number enabled:bool skills:list available_from:date available_until:date activation:EVENTS deactivation:EVENTS is_workface:bool notes:string"},
        {"TASKS","type:work/logistics/inspection/wait duration:duration mode:fixed/quantity/physical crew_required:bool independent_crew:bool crew_occupancy:productive/full noisy:bool spatial:reduce/normal/close traffic_reduction:number"},
        {"EVENTS","status:derived/pending/planned/occurred time:datetime"},
        {"DEPENDENCIES","lag_days:number calendar:calendar_day/workday category:process/material/drawing/inspection/handover/legal/logistics source:manual/process_template/work_template/workface_flow/route_template"},
        {"REQUIREMENTS","demand:number occupancy:full/productive/start/finish/until_release phase_minutes:int release:EVENTS"},
        {"ACTUALS","status:unknown/not_started/in_progress/suspended/completed/cancelled start:datetime finish:datetime resume:datetime completed:number remaining_minutes:int crew:crew"},
        {"MATERIALS","name:string unit:string opening:number opening_at:datetime"},
        {"WORK_STEPS","name:string process:PROCESSES sort_order:int type:work/logistics/inspection/wait/milestone role:prerequisite/execution/postcondition/output trade:TRADES duration_minutes:int calendar:working/elapsed noisy:bool status:derived/pending/planned/occurred notes:string"},
        {"ROUTE_STEPS","route:ROUTES segment:PATH_SEGMENTS reverse:bool demand:number duration_minutes:int sort_order:int"},
        {"ROUTES","name:string alternative:ROUTES trade:TRADES notes:string"},
        {"PROCESSES","name:string trade:TRADES notes:string productivity:number"},
        {"PATH_NODES","name:string type:junction/entrance/loading/elevator/stair/workface notes:string"},
        {"PATH_SEGMENTS","name:string from:PATH_NODES to:PATH_NODES direction:two_way/forward resource:access travel_minutes:int notes:string"},
        {"PROCESS_LINKS","from:PROCESSES to:PROCESSES"},
        {"STEP_LINKS","from:WORK_STEPS to:WORK_STEPS"}
    };
    auto fields=hints.value(section);
    if(section=="TASKS" || section=="EVENTS")
        fields+=" name:string parent:TASKS earliest:datetime priority:int sort_order:int manual_order:bool notes:string calendar:working/elapsed trade:TRADES process:PROCESSES step:WORK_STEPS route:ROUTES instance:TASKS";
    QMap<QString,QString> result;
    for(auto f:fields.split(' ',Qt::SkipEmptyParts))result[f.section(':',0,0)]=f.section(':',1);
    if(section.startsWith("SPACE_") && sectionArguments().contains(section)){
        for(auto flag:flags)result[flag]="bool";
        if(section=="SPACE_STATE")result["at"]="datetime";
    }
    if(section=="PROCESS_LINKS" || section=="STEP_LINKS"){
        result["lag_days"]="number";result["calendar"]="calendar_day/workday";
        result["category"]=fieldHints("DEPENDENCIES").value("category");
    }
    if(section=="TASKS")result["mode"]=modes.join('/');
    if(section=="REQUIREMENTS")result["occupancy"]=occupations.join('/');
    if(section=="ACTUALS")result["status"]=executions.join('/');
    if(section=="DELIVERIES")result["status"]=deliveries.join('/');
    return result;
}


namespace {
QString positional(QString section,QString key){
    if(key=="@material" || section=="DELIVERIES")return "MATERIALS";
    if(key=="@resource" || section=="SPACE_STATE" || (section.startsWith("RESOURCE_") && key=="@id"))return "RESOURCES";
    if(section=="DEPENDENCIES" || section=="PREVIOUS_PLAN" || section.startsWith("SPACE_"))return "activity";
    if(section.startsWith("ACTUAL") || section=="REQUIREMENTS" || section=="MATERIAL_DEMANDS")return "TASKS";
    return {};
}
void conditions(QMap<QString,QString> &fields,QString section,const QMap<QString,QString> &seen){
    auto status=seen.value("status");
    if(section=="TASKS"){
        auto job=seen.value("type","work");
        bool shared=seen.value("crew_required",(job=="work" || job=="logistics")?"true":"false")=="true" &&
            seen.value("independent_crew")!="true";
        if(!shared)fields["mode"]="fixed/physical";
    }
    if(section=="RESOURCES" && seen.value("type")=="crew")fields["crew_demand"]="number";
    if(section=="TASKS" && seen.value("mode")=="quantity" && fields["mode"].contains("quantity")){
        fields["quantity"]="number";fields["productivity"]="number";
    }
    if((section=="TASKS" && fields.contains("quantity")) || (section=="PROCESSES" && seen.contains("productivity"))){
        fields["unit"]="string";fields["efficiency"]="number";
    }
    if(section=="EVENTS" && status!="planned" && status!="occurred")fields.remove("time");
    if(section=="DELIVERIES"){
        if(status!="expected" || seen.contains("time"))fields.remove("source");
        if(status!="received" && (status!="expected" || seen.contains("source")))fields.remove("time");
    }
    if(section=="REQUIREMENTS"){
        auto mode=seen.value("occupancy");
        if(mode!="start" && mode!="finish")fields.remove("phase_minutes");
        if(mode!="until_release")fields.remove("release");
    }
    if(section.startsWith("SPACE_"))for(auto flag:flags)if(seen.contains(flag)){
        for(auto other:flags)if(other!=flag)fields.remove(other);
    }
}
bool required(QString section,QString key){
    static const QMap<QString,QString> mandatory{
        {"FORMAT","version"},{"PROJECT","start"},{"TRADES","name color"},{"RESOURCES","name type"},
        {"TASKS","name quantity productivity"},{"EVENTS","name time"},{"REQUIREMENTS","phase_minutes release"},
        {"PATH_SEGMENTS","name from to resource"},{"PATH_NODES","name"},{"WORK_STEPS","name process"},
        {"PROCESSES","name unit"},{"ROUTES","name"},{"ROUTE_STEPS","route segment duration_minutes"},
        {"PROCESS_LINKS","from to"},{"STEP_LINKS","from to"},{"MATERIALS","name unit opening opening_at"},
        {"MATERIAL_DEMANDS","quantity unit"},{"DELIVERIES","quantity unit status"},{"ACTUALS","status"},
        {"ACTUAL_CONSUMPTION","quantity unit time"},{"ACTUAL_WORK","start finish"},{"ACTUAL_OCCUPANCY","start finish"},
        {"SPACE_STATE","at"},{"RESOURCE_CAPACITY","capacity"},{"RESOURCE_AVAILABILITY","available"},{"CALENDAR_EXCEPTIONS","working"}
    };
    return mandatory.value(section).split(' ').contains(key);
}
}
Completion completions(const Document &rows,QString section,QString line,int cursor,int number){
    Completion out;
    if(cursor<0 || cursor>line.size())return out;
    out.start=out.end=cursor;
    QString key,self;
    QMap<QString,QString> seen;

    // Scan complete tokens on both sides so the suffix and duplicate keys survive.
    static const QRegularExpression words(R"pfl(#[^\n]*|(?:[a-z][a-z_0-9]*=)(?:"(?:\\.|[^"\\])*"?|[^\s"#]*)|[^\s#]+)pfl");
    auto it=words.globalMatch(line);
    int position=0;
    bool keepValue=false;
    while(it.hasNext()){
        auto match=it.next();
        int start=match.capturedStart(),end=match.capturedEnd();
        auto token=match.captured();
        if(token.startsWith('#')){if(cursor>start)return {};break;}
        int eq=token.indexOf('=');
        if(eq<0){
            if(self.isEmpty())self=token;
            if(end<cursor)++position;
        }else seen[token.left(eq)]=token.mid(eq+1);
        if(start<=cursor && cursor<=end){
            out.start=start;out.end=end;
            if(eq>=0 && cursor>start+eq){
                if(token.mid(eq+1).startsWith('"'))return {};
                key=token.left(eq);out.start+=eq+1;
            }else if(eq>=0){out.end=start+eq;keepValue=true;}
        }
    }
    auto prefix=line.mid(out.start,cursor-out.start);
    auto offer=[&](QString value,QString hint={}){
        if(out.values.size()<120 && value.startsWith(prefix,Qt::CaseInsensitive))out.values.insert(value,hint);
    };
    if(line.trimmed().isEmpty() || line.trimmed().startsWith('[')){
        for(auto name:sectionArguments().keys())offer("["+name+"]");
        if(!line.trimmed().isEmpty())return out;
    }
    if(!sectionArguments().contains(section))return out;
    auto fields=fieldHints(section);
    conditions(fields,section,seen);
    if(section=="PROJECT" || section=="FORMAT" || section=="CALENDAR")
        for(const auto &r:rows)if(r.at.section==section && r.at.line!=number)
            for(auto k:r.fields.keys())seen[k]=r.fields.value(k).value;
    auto args=sectionArguments().value(section);
    auto type=fields.value(key);
    if(key.isEmpty() && position<args.size()){
        key=args[position];
        if(key=="@arrow")offer("->");
        type=positional(section,key);
    }
    if(key.isEmpty()){
        static const QMap<QString,QString> descriptions{
            {"name","名称 · 双引号字符串"},{"notes","备注 · 双引号字符串"},{"parent","父任务 · T 编号"},
            {"priority","优先级 · 整数，默认 50"},{"duration","工期 · 默认 480min"},{"lag_days","间隔天数 · 默认 0"},
            {"ignore_noise","忽略噪声限制 · 默认 false"},{"enabled","启用 · 默认 true"},
            {"capacity","容量 · 默认 1"},{"start","开始时刻"},{"sort_order","顺序 · 整数，默认 0"}
        };

        for(auto [field,kind]:fields.asKeyValueRange()){
            if(seen.contains(field) && !(keepValue && field==line.mid(out.start,out.end-out.start)))continue;
            auto hint=descriptions.value(field,kind);
            if(required(section,field))hint+=" · 必填";
            offer(field+(keepValue?"":kind=="string"?"=\"\"":"="),hint);
        }
    }else if(type=="bool"){offer("true");offer("false");}
    else if(type=="string")offer("\"\"");
    else if(type=="days"){offer(weekdays);offer(allDays);}
    else if(type=="intervals")offer("08:00-12:00,13:00-17:00");
    else if(type.contains('/') || type=="1"){
        for(auto option:type.split('/')){
            if(key=="type" && section=="RESOURCES" && !self.startsWith(pf::text::prefix(resourceType(option))))continue;
            offer(option);
        }
    }else if(!type.isEmpty()){
        QSet<QString> excluded,summaries;
        QMultiHash<QString,QString> children;
        for(const auto &r:rows)if(r.at.section=="TASKS" || r.at.section=="EVENTS"){
            auto parent=r.fields.value("parent").value;
            if(!parent.isEmpty()){summaries.insert(parent);children.insert(parent,r.at.entity);}
        }
        if(key=="parent"){
            QStringList pending{self};
            while(!pending.empty()){
                auto id=pending.takeLast();
                if(excluded.contains(id))continue;
                excluded.insert(id);pending.append(children.values(id));
            }
        }
        if(key=="alternative" || key=="@to")excluded.insert(self);
        if(section=="DEPENDENCIES" && key=="@id")excluded.insert(line.simplified().section(' ',2,2));
        if(type=="access")for(const auto &r:rows)if(r.at.section=="PATH_SEGMENTS" && r.at.line!=number)
            excluded.insert(r.fields.value("resource").value);
        QString process=seen.value("process");
        if(section=="STEP_LINKS"){
            auto peer=seen.value(key=="from"?"to":"from");
            for(const auto &r:rows)if(r.at.section=="WORK_STEPS" && r.at.entity==peer)process=r.fields.value("process").value;
        }
        if(key=="from")excluded.insert(seen.value("to"));
        if(key=="to")excluded.insert(seen.value("from"));
        if(section=="DEPENDENCIES" || section.startsWith("SPACE_") || section.startsWith("ACTUAL") || section=="MATERIAL_DEMANDS")
            excluded.unite(summaries);
        static const QRegularExpression identifier("^(?:EV|[TCESRM])?([1-9][0-9]*)$");
        const auto resourceTypes=fieldHints("RESOURCES").value("type").split('/');
        for(const auto &r:rows){
            auto s=r.at.section,id=r.at.entity,name=r.fields.value("name").value;
            auto kind=r.fields.value("type").value;
            if(s!=type && !(type=="activity" && (s=="TASKS" || s=="EVENTS")) &&
               !(s=="RESOURCES" && (type=="crew" || type=="access") && kind==type))continue;
            if(s=="TRADES"){
                if(name.isEmpty() || name.contains(QChar::Null) || name.contains('\r'))continue;
                id=quote(name);
            }else if(identifier.match(id).captured(1).toInt()<=0 || excluded.contains(id))continue;
            if(s=="RESOURCES"){
                if(!resourceTypes.contains(kind) ||
                   !id.startsWith(pf::text::prefix(resourceType(kind))))continue;
                if(section=="REQUIREMENTS" && kind=="crew")continue;
                if(section.startsWith("SPACE_") && kind!="workface" && kind!="access")continue;
            }
            if((s=="TASKS" && !id.startsWith('T')) || (s=="EVENTS" && !id.startsWith("EV")) ||
                (s=="MATERIALS" && !id.startsWith('M')))continue;
            if(s=="WORK_STEPS" && !process.isEmpty() && process!=r.fields.value("process").value)continue;
            if(key=="instance" && id!=self && (process.isEmpty() || r.fields.value("instance").value!=id ||
               r.fields.value("process").value!=process))continue;
            if((s=="TASKS" || s=="EVENTS" || s=="RESOURCES" || s=="MATERIALS" || s=="PROCESSES" ||
                s=="ROUTES" || s=="PATH_NODES" || s=="PATH_SEGMENTS" || s=="WORK_STEPS") &&
               (name.trimmed().isEmpty() || !r.fields.value("name").quoted))continue;
            if(s!="TASKS" && s!="EVENTS" && s!="RESOURCES" && s!="MATERIALS" && s!="TRADES" && id.toInt()<=0)continue;
            offer(id,name+"  L"+QString::number(r.at.line));
            if(out.values.size()==120)break;
        }
    }
    return out;
}
}
