#include "common.h"
#include <QJsonArray>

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
        {"PREVIOUS_PLAN","method:EXECUTION_MODES start:datetime finish:datetime crew:crew intervals:intervals"},
        {"DELIVERIES","quantity:number unit:string status:pending/expected/received source:EVENTS time:datetime"},
        {"MATERIAL_DEMANDS","quantity:number unit:string"},
        {"ACTUAL_CONSUMPTION","quantity:number unit:string time:datetime"},
        {"RESOURCES","name:string type:crew/equipment/workface/access/inspector/resource capacity:number enabled:bool skills:list available_from:date available_until:date activation:EVENTS deactivation:EVENTS is_workface:bool notes:string"},
        {"TASKS","type:work/logistics/inspection/wait duration:duration mode:fixed/quantity/physical/estimate crew_required:bool independent_crew:bool crew_occupancy:productive/full noisy:bool spatial:reduce/normal/close traffic_reduction:number"},
        {"EVENTS","status:derived/pending/planned/occurred time:datetime"},
        {"DEPENDENCIES","lag_days:number calendar:calendar_day/workday category:process/material/drawing/inspection/handover/legal/logistics source:manual/process_template/work_template/workface_flow/route_template"},
        {"REQUIREMENTS","demand:number occupancy:full/productive/start/finish/until_release phase_minutes:int release:EVENTS"},
        {"EXECUTION_MODES","task:TASKS name:string duration:duration productivity:number efficiency:number trade:TRADES"},
        {"MODE_REQUIREMENTS","demand:number occupancy:full/productive"},
        {"MODE_SELECTION","policy:auto/prefer/locked method:EXECUTION_MODES"},
        {"ACTUALS","actual_method:EXECUTION_MODES status:unknown/not_started/in_progress/suspended/completed/cancelled start:datetime finish:datetime resume:datetime completed:number remaining_minutes:int crew:crew"},
        {"MATERIALS","name:string unit:string opening:number opening_at:datetime"},
        {"WORK_STEPS","name:string process:PROCESSES sort_order:int type:work/logistics/inspection/wait/milestone role:prerequisite/execution/postcondition/output trade:TRADES duration_minutes:int calendar:working/elapsed noisy:bool status:derived/pending notes:string"},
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


QString positional(QString section,QString key){
    if(key=="@date" || key=="@arrow")return {};
    if(key=="@material" || section=="DELIVERIES")return "MATERIALS";
    if(key=="@resource" || section=="SPACE_STATE" || (section.startsWith("RESOURCE_") && key=="@id"))return "RESOURCES";
    if(section=="MODE_REQUIREMENTS")return "EXECUTION_MODES";
    if(section=="MODE_SELECTION")return "TASKS";
    if(section=="DEPENDENCIES" || section=="PREVIOUS_PLAN" || section.startsWith("SPACE_"))return "activity";
    if(section.startsWith("ACTUAL") || section=="REQUIREMENTS" || section=="MATERIAL_DEMANDS")return "TASKS";
    return {};
}
bool required(QString section,QString key){
    static const QMap<QString,QString> mandatory{
        {"EXECUTION_MODES","task name"},{"MODE_SELECTION","policy method"},{"FORMAT","version"},{"PROJECT","start"},{"TRADES","name color"},{"RESOURCES","name type"},
        {"TASKS","name quantity productivity unit"},{"EVENTS","name time"},{"REQUIREMENTS","phase_minutes release"},
        {"PATH_SEGMENTS","name from to resource"},{"PATH_NODES","name"},{"WORK_STEPS","name process"},
        {"PROCESSES","name unit"},{"ROUTES","name"},{"ROUTE_STEPS","route segment duration_minutes"},
        {"PROCESS_LINKS","from to"},{"STEP_LINKS","from to"},{"MATERIALS","name unit opening opening_at"},
        {"MATERIAL_DEMANDS","quantity unit"},{"DELIVERIES","quantity unit status"},{"ACTUALS","status"},
        {"ACTUAL_CONSUMPTION","quantity unit time"},{"ACTUAL_WORK","start finish"},{"ACTUAL_OCCUPANCY","start finish"},
        {"SPACE_STATE","at"},{"RESOURCE_CAPACITY","capacity"},{"RESOURCE_AVAILABILITY","available"},{"CALENDAR_EXCEPTIONS","working"}
    };
    return mandatory.value(section).split(' ').contains(key);
}
QString targetType(QString section,QString key,QString hint){
    if(key.startsWith('@'))return positional(section,key);
    if(hint=="crew" || hint=="access")return "RESOURCES";
    return sectionArguments().contains(hint)?hint:QString();
}
bool defines(QString s,QString k){
    return (s=="TRADES" && k=="name") || (k=="@id" && positional(s,k).isEmpty());
}
FieldCondition fieldCondition(const QString &section,const QString &key){
    static const QMap<QString,FieldCondition> rules{
        {"TASKS.quantity",{"mode",{"quantity","estimate"}}},{"TASKS.productivity",{"mode",{"quantity","estimate"}}},
        {"TASKS.unit",{"mode",{"quantity","estimate"}}},{"TASKS.efficiency",{"mode",{"quantity","estimate"}}},
        {"PROCESSES.unit",{"productivity",{}}},{"PROCESSES.efficiency",{"productivity",{}}},
        {"RESOURCES.crew_demand",{"type",{"crew"}}},{"EVENTS.time",{"status",{"planned","occurred"}}},
        {"MODE_SELECTION.method",{"policy",{"prefer","locked"}}},
        {"REQUIREMENTS.phase_minutes",{"occupancy",{"start","finish"}}},
        {"REQUIREMENTS.release",{"occupancy",{"until_release"}}},
        {"DELIVERIES.time",{"status",{"expected","received"}}}
    };
    return rules.value(section+"."+key);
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
    static const QMap<QString,QString> descriptions{
        {"FORMAT","语言版本"},{"PROJECT","工程设置"},{"CALENDAR","周历与工作时段"},
        {"CALENDAR_EXCEPTIONS","指定日期出勤"},{"RESOURCE_AVAILABILITY","资源出勤例外"},
        {"RESOURCE_CAPACITY","每日容量"},{"RESOURCES","资源池"},{"TASKS","任务定义"},
        {"EXECUTION_MODES","施工方式"},{"MODE_REQUIREMENTS","方式设备"},{"MODE_SELECTION","方式策略"},{"EVENTS","零工期事件"},{"DEPENDENCIES","完成到开始关系"},{"REQUIREMENTS","固定资源需求"},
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
            auto rule=fieldCondition(s,k);
            QJsonObject p{{"type",t.contains('/')?"enum":t},{"required",mandatory && rule.key.isEmpty()}};
            if(!rule.key.isEmpty() && s!="DELIVERIES"){
                p["condition"]=rule.key+(rule.values.empty()?" present":"="+rule.values.join('|'));
                p["activeWhen"]=QJsonObject{{"field",rule.key},{"values",QJsonArray::fromStringList(rule.values)}};
                p["requiredWhenActive"]=mandatory;
            }
            if(s=="DELIVERIES" && k=="time"){
                p["requiredWhenActive"]=true;
                p["requiredWhen"]="status=received or (status=expected and source absent)";
                p["condition"]=p["requiredWhen"];
            }
            if(s=="DELIVERIES" && k=="source"){
                p["condition"]="status=pending|received or (status=expected and time absent)";
                p["requiredWhen"]="status=expected and time absent";
            }
            if(s=="TASKS" && k=="duration")p["derivedFor"]=QJsonArray{"estimate"};
            if(s=="TASKS" && k=="mode")
                p["requiresByValue"]=QJsonObject{{"quantity",QJsonObject{{"crew_required",true},{"independent_crew",false}}}};
            if(s=="TASKS" && (k=="crew_required" || k=="independent_crew"))p["newFixedWorkValue"]="false";
            if(s=="TASKS" && k=="crew_required"){
                p["defaultKind"]="expression";
                p["defaultTrueForTypes"]=QJsonArray{"work","logistics"};
            }
            if(s=="REQUIREMENTS" && k=="@resource")p["excludedResourceTypes"]=QJsonArray{"crew"};
            if(s.startsWith("SPACE_") && (k=="@resource" || (s=="SPACE_STATE" && k=="@id")))
                p["resourceTypes"]=QJsonArray{"workface","access"};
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
            if(s=="MODE_REQUIREMENTS" && k=="@resource")p["resourceType"]="equipment";
            if(s=="EXECUTION_MODES" && k!="@id" && k!="name" && k!="task")p["inherits"]="TASKS."+k;
            if(s!="EXECUTION_MODES" && !mandatory && defaults.contains(k) && !(s=="DELIVERIES" && k=="source")){
                auto d=defaults[k];
                if(k=="type" && s=="PATH_NODES")d="junction";
                if(k=="calendar" && fields.contains("lag_days"))d="calendar_day";
                p["default"]=d;
            }
            if(s=="TASKS" && k=="unit")p["nonBlank"]=true;
            if(s=="PROJECT" && k=="name")p["default"]="";
            if(k.endsWith("_minutes"))p["unit"]="min";
            if(k=="duration")p["units"]=QJsonArray{"min","h","wd","d"};
            if(k=="lag_days"){p["unit"]="day";p["range"]="[0,3650000]";}
            if(k=="efficiency")p["range"]="(0,1]";
            if(k=="travel_minutes" || (k=="duration_minutes" && s=="ROUTE_STEPS"))p["minimum"]=5;
            if(k=="crew_max_daily_hours")p["range"]="(0,24] | none";
            if(k=="priority")p["minimum"]=-2147483647;
            if(k=="workdays")p["enum"]=QJsonArray{weekdays,allDays};
            if(p["type"]=="id"){
                auto group=target.isEmpty()?s:target;
                p["leadingZerosAllowed"]=group!="TASKS" && group!="EVENTS" && group!="activity" &&
                    group!="RESOURCES" && group!="MATERIALS" && group!="EXECUTION_MODES";
            }
            if(k=="unit" || k=="trade" || k=="skills")p["quoting"]="optional";
            props[k]=p;
        }
        QJsonObject spec{{"arguments",QJsonArray::fromStringList(args)},{"fields",props},
            {"singletonKeys",s=="PROJECT" || s=="CALENDAR" || s=="FORMAT"},
            {"description",s.startsWith("SPACE_")?"每行恰选一个空间属性":descriptions.value(s)}};
        if(s.startsWith("SPACE_"))spec["exactlyOne"]=QJsonArray::fromStringList(flags);
        if(s=="DELIVERIES")spec["byStatus"]=QJsonObject{
            {"pending",QJsonObject{{"forbidden",QJsonArray{"time"}}}},
            {"expected",QJsonObject{{"exactlyOne",QJsonArray{"time","source"}}}},
            {"received",QJsonObject{{"required",QJsonArray{"time"}}}}};
        sections[s]=spec;
    }
    return {{"schema_version",1},{"pfl_version",1},{"repeatSections",true},{"sections",sections},
        {"validation","planforge-cli validate FILE --json (PFL100..PFL500)"},
        {"namespaces",QJsonArray{"T|EV","C|E|S|R","M","XM"}},{"activity",QJsonArray{"TASKS","EVENTS"}},
        {"prefixes",QJsonObject{{"TASKS","T"},{"EVENTS","EV"},{"RESOURCES","C|E|S|R"},{"EXECUTION_MODES","XM"},{"MATERIALS","M"}}},{"idRange","1..2147483647"}};
}
}
