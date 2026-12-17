#include <QJsonArray>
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
        {"PREVIOUS_PLAN","start:datetime finish:datetime crew:crew intervals:intervals"},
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
    if(section=="RESOURCES")result["crew_demand"]="number";
    if(section=="TASKS"){result["mode"]=modes.join('/');result["quantity"]="number";result["productivity"]="number";}
    if(section=="TASKS" || section=="PROCESSES"){result["unit"]="string";result["efficiency"]="number";}
    if(section=="REQUIREMENTS")result["occupancy"]=occupations.join('/');
    if(section=="ACTUALS")result["status"]=executions.join('/');
    if(section=="DELIVERIES")result["status"]=deliveries.join('/');
    return result;
}


namespace {
QString positional(QString section,QString key){
    if(key=="@date" || key=="@arrow")return {};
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
    if(section=="RESOURCES" && seen.value("type")!="crew")fields.remove("crew_demand");
    if(section=="TASKS" && (seen.value("mode")!="quantity" || !fields["mode"].contains("quantity"))){
        fields.remove("quantity");fields.remove("productivity");
        fields.remove("unit");fields.remove("efficiency");
    }
    if(section=="PROCESSES" && !seen.contains("productivity")){
        fields.remove("unit");fields.remove("efficiency");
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

namespace pf::text {
namespace {
QString targetType(QString section,QString key,QString hint){
    if(key.startsWith('@'))return positional(section,key);
    if(hint=="crew" || hint=="access")return "RESOURCES";
    return sectionArguments().contains(hint)?hint:QString();
}
bool defines(QString s,QString k){
    return (s=="TRADES" && k=="name") || (k=="@id" && positional(s,k).isEmpty());
}
}
ReferenceIndex references(const Document &rows,ForwardReferences *outgoing){
    if(outgoing)outgoing->clear();
    ReferenceIndex index;
    auto add=[&](Symbol key,Reference hit){
        index[key].append(hit);
        if(outgoing && !hit.definition)(*outgoing)[hit.at.line].append({key,hit});
    };
    QMap<QString,QMap<QString,QString>> hints;
    for(const auto &row:rows){
        const auto &s=row.at.section;
        if(!hints.contains(s))hints[s]=fieldHints(s);
        for(auto [k,f]:row.fields.asKeyValueRange()){
            if(s=="RESOURCES" && k=="skills" && f.value!="[]"){
                auto at=f.at;
                at.column+=int(f.quoted);
                int i=0;
                for(const auto &name:f.value.split(',')){
                    at.length=row.skillWidths.value(i++,int(name.size()));
                    add({"TRADES",name},{at,k,false});
                    at.column+=at.length+1;
                }
                continue;
            }
            bool def=defines(s,k);
            QString type=def?s:targetType(s,k,hints[s].value(k));
            if(type.isEmpty())continue;
            if(type=="activity")type=f.value.startsWith("EV")?"EVENTS":"TASKS";
            auto id=f.value;
            if(type!="TRADES" && id.toInt()>0)id=QString::number(id.toInt());
            add({type,id},{f.at,k,def});
        }
    }
    return index;
}
QJsonObject languageSchema(){
    static const QMap<QString,QString> defaults{
        {"objective","stable"},{"resource_leveling","delay"},{"crew_max_daily_hours","8"},
        {"crew_max_consecutive_days","0"},{"pool","explicit"},{"workdays",weekdays},
        {"sessions","08:00-12:00,13:00-17:00"},{"ignore_noise","false"},{"capacity","1"},
        {"crew_demand","1"},{"enabled","true"},{"skills","[]"},{"is_workface","false"},
        {"notes",""},{"type","work"},{"duration","480min"},{"mode","fixed"},{"efficiency","1"},
        {"calendar","working"},{"trade","杂工"},{"crew_required","type in [work,logistics]"},
        {"independent_crew","false"},{"crew_occupancy","productive"},{"noisy","false"},
        {"priority","50"},{"sort_order","0"},{"manual_order","false"},{"spatial","reduce"},
        {"traffic_reduction","1"},{"status","derived"},{"lag_days","0"},{"category","process"},
        {"source","manual"},{"demand","1"},{"occupancy","full"},{"role","execution"},
        {"duration_minutes","480"},{"direction","two_way"},{"travel_minutes","10"},{"reverse","false"}
    };
    static const QMap<QString,QString> conditions{
        {"TASKS.quantity","mode=quantity"},{"TASKS.productivity","mode=quantity"},
        {"TASKS.unit","mode=quantity"},{"TASKS.efficiency","mode=quantity"},
        {"PROCESSES.unit","productivity present"},{"PROCESSES.efficiency","productivity present"},
        {"RESOURCES.crew_demand","type=crew"},{"EVENTS.time","status=planned|occurred"},
        {"REQUIREMENTS.phase_minutes","occupancy=start|finish"},{"REQUIREMENTS.release","occupancy=until_release"},
        {"DELIVERIES.time","received required, expected xor source"}
    };
    static const QMap<QString,QString> descriptions{
        {"FORMAT","语言版本"},{"PROJECT","工程设置"},{"CALENDAR","周历与工作时段"},
        {"CALENDAR_EXCEPTIONS","指定日期出勤"},{"RESOURCE_AVAILABILITY","资源出勤例外"},
        {"RESOURCE_CAPACITY","每日容量"},{"RESOURCES","资源池"},{"TASKS","任务定义"},
        {"EVENTS","零工期事件"},{"DEPENDENCIES","完成到开始关系"},{"REQUIREMENTS","固定资源需求"},
        {"ACTUALS","执行状态"},{"ACTUAL_WORK","实际工作区间"},{"ACTUAL_OCCUPANCY","实际资源占用"},
        {"MATERIALS","期初库存"},{"DELIVERIES","材料到货"},{"MATERIAL_DEMANDS","材料需求"},
        {"ACTUAL_CONSUMPTION","实际消耗"},{"PREVIOUS_PLAN","工程内历史基准"},{"TRADES","工种名称与颜色"},
        {"PROCESSES","工序模板"},{"WORK_STEPS","工序步骤"},{"PROCESS_LINKS","工序生成关系规则"},
        {"STEP_LINKS","步骤生成关系规则"},{"PATH_NODES","路径节点"},{"PATH_SEGMENTS","通道路段"},
        {"ROUTES","物流路线"},{"ROUTE_STEPS","路线分段"}
    };
    QJsonObject sections;
    for(auto [s,args]:sectionArguments().asKeyValueRange()){
        auto fields=fieldHints(s);
        for(auto k:args)fields[k]=k=="@date"?"date":k=="@arrow"?"->":"id";
        QJsonObject props;
        for(auto [k,t]:fields.asKeyValueRange()){
            bool mandatory=k.startsWith('@') || required(s,k);
            auto when=conditions.value(s+"."+k);
            QJsonObject p{{"type",t.contains('/')?"enum":t},{"required",mandatory && when.isEmpty()}};
            if(!when.isEmpty()){p["condition"]=when;p["requiredWhenActive"]=mandatory;}
            if(t.contains('/'))p["enum"]=QJsonArray::fromStringList(t.split('/'));
            if(defines(s,k))p["defines"]=s;
            if(k=="skills"){p["references"]="TRADES";p["separator"]=",";}
            if(k=="name" || k=="color" || k=="notes")p["quoted"]=true;
            if(k=="version"){p["type"]="int";p["enum"]=QJsonArray{"1"};}
            if(k=="@arrow"){p["type"]="literal";p["literal"]="->";}
            if(t=="bool")p["enum"]=QJsonArray{"false","true"};
            if(t=="number" && k!="opening")p["minimum"]=0;
            if(k=="quantity" || k=="productivity" || k=="crew_demand" || k=="demand"){
                p.remove("minimum");p["exclusiveMinimum"]=0;
            }
            if(k=="phase_minutes" || k=="remaining_minutes" || (s=="RESOURCE_CAPACITY" && k=="capacity"))p["minimum"]=1;
            if(k=="crew_max_consecutive_days" || (s=="WORK_STEPS" && k=="duration_minutes"))p["minimum"]=0;
            if(k=="crew_max_daily_hours"){p.remove("minimum");p["unit"]="h";p["special"]="none";}
            if(k=="productivity")p["unit"]="unit/h";
            auto target=targetType(s,k,t);
            if(!target.isEmpty()){
                p["references"]=target;
                p["type"]=target=="TRADES"?"label":"id";
                if(t=="access" || t=="crew")p["resourceType"]=t;
            }
            if(!mandatory && defaults.contains(k) && !(s=="DELIVERIES" && k=="source")){
                auto d=defaults[k];
                if(k=="type" && s=="PATH_NODES")d="junction";
                if(k=="calendar" && fields.contains("lag_days"))d="calendar_day";
                p["default"]=d;
            }
            if(s=="TASKS" && k=="unit")p["default"]="";
            if(s=="PROJECT" && k=="name")p["default"]="";
            if(k.endsWith("_minutes"))p["unit"]="min";
            if(k=="duration")p["units"]=QJsonArray{"min","h","wd","d"};
            if(k=="lag_days"){p["unit"]="day";p["range"]="[0,3650000]";}
            if(k=="efficiency")p["range"]="(0,1]";
            if(k=="travel_minutes" || (k=="duration_minutes" && s=="ROUTE_STEPS"))p["minimum"]=5;
            if(k=="crew_max_daily_hours")p["range"]="(0,24] | none";
            if(k=="priority")p["minimum"]=-2147483647;
            if(k=="workdays")p["enum"]=QJsonArray{weekdays,allDays};
            props[k]=p;
        }
        sections[s]=QJsonObject{{"arguments",QJsonArray::fromStringList(args)},{"fields",props},
            {"singletonKeys",s=="PROJECT" || s=="CALENDAR" || s=="FORMAT"},
            {"description",s.startsWith("SPACE_")?"每行恰选一个空间属性":descriptions.value(s)}};
    }
    return {{"schema_version",1},{"pfl_version",1},{"repeatSections",true},{"sections",sections},
        {"validation","planforge-cli validate FILE --json (PFL100..PFL500)"},
        {"namespaces",QJsonArray{"T|EV","C|E|S|R","M"}},{"activity",QJsonArray{"TASKS","EVENTS"}},
        {"prefixes",QJsonObject{{"TASKS","T"},{"EVENTS","EV"},{"RESOURCES","C|E|S|R"},{"MATERIALS","M"}}},{"idRange","1..2147483647"}};
}
}
